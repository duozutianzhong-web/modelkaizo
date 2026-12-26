// The browser's end of engine/src/tunnel.h, which says how it works: asks the engine through a relay that learns next to nothing.
const enc = new TextEncoder(), dec = new TextDecoder(), sub = crypto.subtle, SIZE = 32, KEYS = "modelkaizo tunnel 1 ";
export const hex = b => Array.from(b, x => x.toString(16).padStart(2, "0")).join(""), unhex = s => Uint8Array.from(s.match(/../g) || [], x => parseInt(x, 16));
const join = (...l) => { const r = new Uint8Array(l.reduce((n, x) => n + x.length, 0)); let i = 0; for (const x of l) { r.set(x, i); i += x.length; } return r; };
const text64 = b => { let s = ""; for (let i = 0; i < b.length; i += 24573) s += btoa(String.fromCharCode(...b.subarray(i, i + 24573))); return s; };  // a multiple of 3 at a time
const bytes64 = s => Uint8Array.from(atob(s), c => c.charCodeAt(0));

// X25519 (RFC 7748) for browsers whose WebCrypto lacks it. How long it takes depends on the key, which is used for one question only.
const P = 2n ** 255n - 19n, mod = x => (x %= P) < 0n ? x + P : x, number = b => BigInt("0x" + hex(Uint8Array.from(b).reverse()));
export function x25519(scalar, point) {
  const k = Uint8Array.from(scalar), x = Uint8Array.from(point); k[0] &= 248; k[31] = k[31] & 127 | 64; x[31] &= 127;
  const n = number(k), u = mod(number(x)); let a = 1n, b = u, c = 0n, d = 1n;
  for (let i = 254n; i >= 0n; i--) {
    const bit = n >> i & 1n; if (bit) [a, b, c, d] = [b, a, d, c];
    const s = a + c, t = a - c, ss = mod(s * s), tt = mod(t * t), e = ss - tt, v = mod(t * (b + d)), w = mod(s * (b - d));
    a = mod(ss * tt); c = mod(e * (ss + 121665n * e)); b = mod((v + w) ** 2n); d = mod(u * mod((v - w) ** 2n)); if (bit) [a, b, c, d] = [b, a, d, c];
  }
  let inverse = 1n; for (let e = P - 2n, y = c; e; e >>= 1n, y = mod(y * y)) if (e & 1n) inverse = mod(inverse * y);
  return unhex(mod(a * inverse).toString(16).padStart(64, "0")).reverse();
}
// A new key: {known, with(other) -> what both agree on}
export const own = { new() { const s = crypto.getRandomValues(new Uint8Array(SIZE)); return { known: x25519(s, [9, ...Array(31).fill(0)]), with: async p => x25519(s, p) }; } };
export const native = { async new() {
  const k = await sub.generateKey({ name: "X25519" }, false, ["deriveBits"]);
  return { known: new Uint8Array(await sub.exportKey("raw", k.publicKey)), with: async p => new Uint8Array(await sub.deriveBits({ name: "X25519", public: await sub.importKey("raw", p, { name: "X25519" }, false, []) }, k.privateKey, 256)) };
} };
let way; const fresh = async () => { if (way) return way.new(); try { const k = await native.new(); await k.with(k.known); way = native; return k; } catch { way = own; return own.new(); } };

const agree = async (k, p) => { const s = await k.with(p); if (s.every(x => !x)) throw Error("not a key"); return s; };
const derive = async (salt, key, what, use) => sub.deriveKey({ name: "HKDF", hash: "SHA-256", salt, info: enc.encode(KEYS + what) }, await sub.importKey("raw", key, "HKDF", false, ["deriveKey"]), { name: "AES-GCM", length: 256 }, false, [use]);
const nonce = n => { const b = new Uint8Array(12); new DataView(b.buffer).setBigUint64(4, BigInt(n)); return b; };
const padded = (b, to) => { const r = new Uint8Array(Math.ceil((b.length + 17) / to) * to - 16); r.set(b); r[b.length] = 128; return r; };  // with room for the 16 bytes of the seal

// The frames of an answer, one after the other. Fails when one is missing, comes twice or was changed, and when it breaks off before the end.
async function* frames(body, key) {
  const from = body.getReader(); let rest = "", n = 0, whole = false; const d = new TextDecoder();
  try {
    for (;;) {
      const { done, value } = await from.read(); if (done) throw Error("cut off"); const lines = (rest + d.decode(value, { stream: true })).split("\n"); rest = lines.pop();
      for (const l of lines) {
        const b = new Uint8Array(await sub.decrypt({ name: "AES-GCM", iv: nonce(n++) }, key, bytes64(l))); let e = b.length; while (e && !b[e - 1]) e--; if (b[e - 1] != 128) throw Error("not a frame");
        whole = b[0] == 2; yield [b[0], b.subarray(1, e - 1)]; if (whole) return;
      }
    }
  } finally { if (whole) from.read().catch(() => {}); else from.cancel().catch(() => {}); }  // left alone, it closes by itself
}
// Sends and takes back text. The way with `progress` tells how much has gone.
const send = (url, body, { signal, progress }) => !progress ? fetch(url, { method: "POST", headers: { "Content-Type": "text/plain" }, body, signal }) : new Promise((ok, no) => {
  const x = new XMLHttpRequest, stop = () => { x.abort(); no(new DOMException("stopped", "AbortError")); }; if (signal?.aborted) return stop(); signal?.addEventListener("abort", stop);
  x.open("POST", url); x.setRequestHeader("Content-Type", "text/plain"); x.upload.onprogress = e => progress(e.loaded / e.total); x.onload = () => ok(new Response(x.responseText, { status: x.status })); x.onerror = () => no(TypeError("not connected")); x.send(body);
});

// engine: its public key as in the link. Returns something like fetch(path, {method, headers, body, signal, progress}) for the person with this secret.
// 421: this is not the engine that the link is for, or the relay changes what is said. Other errors that a relay names itself come without a text.
export function tunnel(engine, secret) {
  const lasting = unhex(engine); let passing, asking, ahead = 0;  // asking: for the passing key, once for all who wait. ahead: how many seconds the engine's clock is
  const refused = r => new Response(null, { status: [200, 400, 409].includes(r.status) ? 421 : r.status });
  const begin = async () => { const mine = await fresh(); return { mine, first: await agree(mine, lasting), salt: join(lasting, mine.known) }; };
  // How an answer begins, and the frames that follow. Null: it cannot be opened.
  const said = async (r, key) => {
    const f = frames(r.body, key); let first; try { first = (await f.next()).value; } catch (e) { if (e.name == "OperationError" || e.name == "InvalidCharacterError") return null; throw e; }
    if (first[0]) throw Error("no beginning"); const h = JSON.parse(dec.decode(first[1])); if (/^[0-9a-f]{64}$/.test(h.key)) passing = unhex(h.key); ahead = h.now - Date.now() / 1000; return [h, f];
  };
  // Says that there is another passing key, and that nothing has been done. Sealed for this question, so that only the engine can, and only of this one.
  const again = async (r, { first }, salt) => {
    if (r.status != 409) return false; const t = await r.text(), i = t.indexOf("\n"); let random; try { random = bytes64(t.slice(0, Math.max(0, i))); } catch { return false; }
    const a = await said(new Response(t.slice(i + 1)), await derive(join(salt, random), first, "again", "decrypt")).catch(() => null); if (a) await a[1].next(); return !!a;
  };
  const hello = async () => { const b = await begin(), r = await send("/api/sealed/lapse", text64(b.mine.known), {}); return await again(r, b, b.salt) ? null : refused(r); };
  const once = async (url, path, o) => {
    if (!passing) { const no = await (asking ??= hello().finally(() => { asking = null; })); if (no) return no.clone(); }
    const p = passing, b = await begin(), all = join(b.salt, p), key = join(b.first, await agree(b.mine, p)), answer = await derive(all, key, "answer", "decrypt");
    const head = JSON.stringify({ method: o.method || "GET", path, type: o.headers?.["Content-Type"] || "", now: Date.now() / 1000 + ahead }), text = padded(join(unhex(secret), enc.encode(head + "\n"), enc.encode(o.body || "")), 256);
    const r = await send(url, text64(join(b.mine.known, p, new Uint8Array(await sub.encrypt({ name: "AES-GCM", iv: nonce(0) }, await derive(all, key, "question", "encrypt"), text)))), o);
    if (await again(r, b, all)) return null; const a = r.status == 200 && await said(r, answer); if (!a) return refused(r);
    const [h, f] = a; return new Response(new ReadableStream({
      async pull(c) { const { value: [kind, data] } = await f.next(); if (kind == 1) c.enqueue(data); else if (kind == 2) { c.close(); f.next(); } else throw Error("not a frame"); }, cancel() { return f.return(); }
    }), { status: h.status, headers: { "Content-Type": h.type } });
  };
  return async (path, o = {}) => {
    const read = (o.method || "GET") == "GET", url = read || path == "/api/files" || path == "/api/early" ? "/api/sealed/lapse" : "/api/sealed";
    for (let i = 0, lost = !read; ; i++) {
      const r = await once(url, path, o).catch(e => { if (lost || o.signal?.aborted) throw e; return 0; });
      if (!lost && (r === 0 || r?.status == 503)) { lost = true; await new Promise(ok => setTimeout(ok, 500)); continue; }  // reading can be asked for again; the relay cannot do it for us, as nothing is accepted twice
      if (r) return r; if (i > 3) return new Response(null, { status: 503 });
    }
  };
}
