// Turns a file into plain text for the model, in the browser and without any library: text and code, PDF, Word, Excel, PowerPoint,
// OpenDocument, EPUB, HTML, RTF, e-mail. Nothing in a file is ever run or fetched, and what a damaged or malicious file can cost is bounded.
//   read(file, progress) -> {name, kind: "text", text, pages?, note?}; progress(part) with 0..1; errors carry a sentence for the user.
const MB = 1 << 20, MAX_FILE = 300 * MB, MAX_PLAIN = 24 * MB, MAX_TEXT = 3e6, MAX_XML = 64 * MB, MAX_TREE = 24 * MB, MAX_UNPACKED = 512 * MB, STUCK = 60e3;

export async function read(file, progress = () => {}) {
  if (file.size > MAX_FILE) fail(`大きすぎます (${Math.round(file.size / MB)}MB)。読めるのは${MAX_FILE / MB}MBまでです。`);
  if (!file.size) fail("空のファイルです。");
  if (typeof Worker == "undefined" || typeof document == "undefined") return convert(file, progress);
  // In a worker the page stays responsive, and a file that hangs or fills the memory takes only the worker with it.
  return new Promise((done, bad) => {
    let w, watch, alive = false;
    const end = (f, x) => { clearTimeout(watch); w?.terminate(); f(x); }, here = () => end(done, convert(file, progress));
    const wait = () => { clearTimeout(watch); watch = setTimeout(() => end(bad, new Error("最後まで読めませんでした。壊れているか、複雑すぎるようです。")), STUCK); };
    try { w = new Worker(import.meta.url, { type: "module" }); } catch { return here(); }
    w.onmessage = ({ data }) => { alive = true; wait(); "part" in data ? progress(data.part) : data.error ? end(bad, new Error(data.error)) : data.result && end(done, data.result); };
    w.onerror = e => { e.preventDefault?.(); alive ? end(bad, new Error("読めませんでした。メモリが足りないか、壊れているようです。")) : here(); };
    wait(); w.postMessage(file);
  });
}
if (typeof WorkerGlobalScope != "undefined" && self instanceof WorkerGlobalScope) {
  self.onmessage = async ({ data }) => {
    try { self.postMessage({ result: await convert(data, part => self.postMessage({ part })) }); } catch (e) { self.postMessage({ error: e.message || String(e) }); }
  };
  self.postMessage({ ready: true });
}

class Unreadable extends Error {}
const fail = text => { throw new Unreadable(text); };
let rested = 0;
const breathe = async () => { if (performance.now() - rested > 30) { await new Promise(r => setTimeout(r)); rested = performance.now(); } };

async function convert(file, progress) {
  rested = performance.now();
  const name = file.name, ext = /\.([^.]{1,8})$/.exec(name)?.[1].toLowerCase() ?? "", head = new Uint8Array(await file.slice(0, 1100).arrayBuffer()), start = latin(head), magic = s => start.startsWith(s);
  const all = async (max = MAX_FILE) => new Uint8Array(await file.slice(0, max).arrayBuffer());
  const refuse = [
    [/^\x89PNG|^\xff\xd8\xff|^GIF8|^RIFF.{4}WEBP|^BM.{4}\0\0\0\0|^II\*\0|^MM\0\*|^.{4}ftyp(hei|mif|avif)/s, "画像です。文字のファイルとしては読めません。"],
    [/^.{4}ftyp|^ID3|^\xff[\xfb\xf3\xf2]|^OggS|^fLaC|^RIFF|^\x1aE\xdf\xa3|^\0\0\x01[\xba\xb3]/s, "音声か動画です。読めるのは文字の入ったファイルだけです。"],
    [/^7z\xbc\xaf|^Rar!|^\x1f\x8b|^BZh|^\xfd7zXZ|^\x28\xb5\x2f\xfd/s, "圧縮されたファイルです。中のファイルを取り出してから追加してください。"],
    [/^MZ|^\x7fELF|^\xcf\xfa\xed\xfe|^\0asm/s, "プログラムです。読めるのは文字の入ったファイルだけです。"]];
  for (const [re, why] of refuse) if (re.test(start)) fail(why);
  let r, z;
  try {
    if (/%PDF-\d/.test(start)) r = await pdf(await all(), progress);
    else if (magic("PK\x03\x04") || magic("PK\x05\x06")) r = await office(z = await Zip.open(file), progress);
    else if (magic("\xd0\xcf\x11\xe0")) r = old(await all());
    else if (/^\s*{\\rtf/.test(start)) r = rtf(await all(MAX_PLAIN));
    else r = plain(await all(MAX_PLAIN), name, ext, file.size > MAX_PLAIN);
  } catch (e) {
    if (e instanceof Unreadable) throw e;
    throw new Unreadable("読めませんでした。壊れているか、対応していない形式のようです。", { cause: e });
  }
  const { text, note, pages } = typeof r == "string" ? { text: r } : r, notes = note ? [note] : []; if (z?.cut) notes.push("大きいため、途中までを読みました。");
  let t = tidy(text);
  if (t.length > MAX_TEXT) { t = t.slice(0, MAX_TEXT); notes.push(`長いため、はじめの${MAX_TEXT / 1e4}万文字だけを読みました。`); }
  if (!t) fail("読める文字がありません。");
  progress(1);
  return { name, kind: "text", text: t, ...pages && { pages }, ...notes.length && { note: notes.join(" ") } };
}

// --- Bytes and characters
const latin = b => { let s = ""; for (let i = 0; i < b.length; i += 8192) s += String.fromCharCode.apply(null, b.subarray(i, i + 8192)); return s; };
const bytes = s => Uint8Array.from(s, c => c.charCodeAt(0));
const decoders = {};
const decode = (b, code = "utf-8") => { try { return (decoders[code] ??= new TextDecoder(code)).decode(b); } catch { return new TextDecoder().decode(b); } };
const find = (b, word, from = 0, to = b.length) => { const c = word.charCodeAt(0), n = word.length; for (let i = b.indexOf(c, from); i >= 0 && i + n <= to; i = b.indexOf(c, i + 1)) { let k = 1; while (k < n && b[i + k] == word.charCodeAt(k)) k++; if (k == n) return i; } return -1; };
const tidy = t => t.replace(/\r\n?/g, "\n").replace(/[\0-\x08\x0b\x0c\x0e-\x1f\x7f\ufeff\u200b\u2060\ufffe\uffff]/g, "").replace(/[ \t\u3000]+$/gm, "").replace(/\n{3,}/g, "\n\n").replace(/^\n+|\s+$/g, "");
const WIDE = /[\u1100-\u115f\u2e80-\u303e\u3041-\ua4cf\uac00-\ud7a3\uf900-\ufaff\ufe30-\ufe4f\uff00-\uff60\uffe0-\uffe6\u{20000}-\u{3ffff}]/u;
// Two lines of one paragraph become one: no space in Japanese, a hyphen at the end of a line goes when the word goes on.
const glue = (a, b) => { if (!a || !b) return a + b; if (/[A-Za-zÀ-ž]{2}[-\u00ad\u2010]$/.test(a) && /^[a-zß-ž]{2}/.test(b)) return a.slice(0, -1) + b; const x = a.at(-1), y = b[0]; return /\s/.test(x + y) || WIDE.test(x) || WIDE.test(y) || /[-/]$/.test(a) && /^\w/.test(b) ? a + b : a + " " + b; };
const row = cells => { let n = cells.length; while (n && !cells[n - 1]) n--; return cells.slice(0, n).map(c => String(c ?? "").replace(/\s*\n\s*/g, " ").trim()).join(" | "); };

// Which encoding a text has. Japanese ones first: what decodes without errors and looks like Japanese wins.
function plainText(b, hint) {
  if (b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) return decode(b.subarray(3));
  if (b[0] == 0xff && b[1] == 0xfe) return decode(b, "utf-16le");
  if (b[0] == 0xfe && b[1] == 0xff) return decode(b, "utf-16be");
  const some = b.subarray(0, 65536), zero = [0, 0];
  for (let i = 0; i < some.length; i++) if (!some[i]) zero[i & 1]++;
  if (zero[0] + zero[1] > some.length / 20 && Math.min(...zero) < Math.max(...zero) / 8) return decode(b, zero[1] > zero[0] ? "utf-16le" : "utf-16be");
  if (find(some, "\x1b$") >= 0) { const t = decode(b, "iso-2022-jp"); if (!t.includes("\ufffd")) return t; }
  const u = decode(b), wrong = u.match(/\ufffd/g)?.length ?? 0;
  if (!wrong || wrong < 4 && b.length > 200 && /[^\0-\x7f\ufffd]{4}/.test(u)) return u;
  if (hint && !/^utf-?8$/i.test(hint)) { const t = decode(b, hint); if (!t.includes("\ufffd")) return t; }
  let best = -Infinity, code;
  for (const c of ["shift_jis", "euc-jp", "gb18030", "big5", "euc-kr", "windows-1252"]) {
    const t = decode(some, c).replace(/\ufffd$/, ""), n = re => t.match(re)?.length ?? 0, high = n(/[^\0-\x7f]/gu) || 1;
    const score = (c == "windows-1252" ? n(/[a-z][\u00c0-\u00ff’](?![\u00c0-\u00ff])|(?<![\u00c0-\u00ff])[\u00c0-\u00ff][a-z]|[“”‘’–…€£«»°§©®]/gi) - n(/[\u0080-\u009f\u00c0-\u00ff]{3}/g) * 3
      : n(/[\u3041-\u30ff、。「」]/g) * 2 + n(/[\u4e00-\u9fff]/g) * (c == "euc-kr" ? -2 : 1) + n(/[\uac00-\ud7a3]/g) * 1.4 + n(/[\uff01-\uff5e]/g) - n(/[\uff61-\uff9f]/g) * .4 - n(/[a-z][\u4e00-\u9fff](?=[a-z ])/gi) * 3) / high
      - n(/[\ufffd\ue000-\uf8ff]/g) * 20 / high - (!/jis|jp/.test(c) ? .3 : high > 24 && !n(/[\u3041-\u30ff]/) ? .5 : 0);
    if (score > best) best = score, code = c;
  }
  return decode(b, code);
}
function plain(b, name, ext, cut) {
  const start = latin(b.subarray(0, 2048)), html = /^(html?|xhtml|mhtml?|mht)$/.test(ext) || /^\s*(<!--.*?-->\s*)*<(!doctype\s+html|html)[\s>]/is.test(start);
  if (/^(eml|mht|mhtml)$/.test(ext) || /^(received|return-path|mime-version|message-id|delivered-to|from):[ \t].*\n(?:.*\n)*(subject|content-type):/i.test(start)) return mail(b);
  const t = plainText(b, /<meta[^>]+charset\s*=\s*["']?([\w-]+)|^<\?xml[^>]+encoding=["']([\w-]+)/i.exec(start)?.slice(1).find(x => x));
  if ((t.slice(0, 1e5).match(/[\0-\x08\x0e-\x1a\x1c-\x1f\ufffd]/g)?.length ?? 0) > Math.min(t.length, 1e5) / 200) fail("文字のファイルではないようです。読めるのは、文字とプログラムのファイル、PDF、Word、Excel、PowerPoint、OpenDocument、EPUB、HTML、RTF、メールです。");
  const note = cut && `大きいため、はじめの${MAX_PLAIN / MB}MBだけを読みました。`;
  if (html) return { text: page(t), note };
  if (ext == "ipynb") try { return notebook(JSON.parse(t)); } catch {}
  return { text: t, note };
}
const notebook = j => { const s = x => [].concat(x ?? "").join(""); return j.cells.map(c => c.cell_type == "code" ? "```\n" + s(c.source) + "\n```" + (c.outputs ?? []).map(o => { const t = s(o.text ?? o.data?.["text/plain"] ?? (o.ename && `${o.ename}: ${o.evalue}`)); return t && "\n出力:\n" + t.slice(0, 2e4); }).join("") : s(c.source)).join("\n\n"); };

// --- Unpacking. Deflate is written out because the browser's own gives nothing back from a stream with one damaged byte.
const LEN = [], DIST = [];
for (let i = 0, a = 3, b = 1; i < 30; i++) { const e = i < 8 ? 0 : (i >> 2) - 1, d = i < 4 ? 0 : (i >> 1) - 1; if (i < 28) LEN.push(a << 4 | e); a += 1 << e; DIST.push([b, d]); b += 1 << d; }
LEN.push(258 << 4, 0, 0);
const tree = lens => {
  const n = new Uint16Array(16), next = new Uint16Array(17); let max = 1;
  for (const l of lens) if (l) { n[l]++; if (l > max) max = l; }
  for (let i = 1, c = 0; i < 16; i++) next[i] = c = c + n[i - 1] << 1;
  const t = new Uint16Array(1 << max);
  for (let s = 0; s < lens.length; s++) { const l = lens[s]; if (!l) continue; let c = next[l]++, r = 0; for (let i = 0; i < l; i++) r = r << 1 | c & 1, c >>= 1; for (; r < t.length; r += 1 << l) t[r] = s << 4 | l; }
  return t;
};
let fixed;
function inflate(b, max = MAX_XML, p = 0) {
  let out = new Uint8Array(Math.min(max, Math.max(1024, b.length * 4))), n = 0, hold = 0, have = 0, last = 0;
  const need = k => { while (have < k) hold |= b[p++] << have, have += 8; }, take = k => { need(k); const v = hold & (1 << k) - 1; hold >>>= k; have -= k; return v; };
  const code = t => { need(15); const v = t[hold & t.length - 1], l = v & 15; hold >>>= l; have -= l; return l ? v >> 4 : -1; };
  const room = k => { if (n + k > out.length) { const o = new Uint8Array(Math.min(max, Math.max(n + k, out.length * 2))); o.set(out); out = o; } return n + k <= out.length; };
  if ((b[0] & 15) == 8 && !((b[0] << 8 | b[1]) % 31)) p = 2;
  while (!last && p <= b.length + 2) {
    last = take(1); const type = take(2); let lit, dist;
    if (type == 3) break;
    if (!type) {
      p -= have >> 3; hold = have = 0; const k = Math.min(b[p] | b[p + 1] << 8, b.length - p - 4); p += 4;
      if (!(k >= 0) || !room(k)) break; out.set(b.subarray(p, p + k), n); n += k; p += k; continue;
    }
    if (type == 1) [lit, dist] = fixed ??= [tree(Uint8Array.from({ length: 288 }, (_, i) => i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8)), tree(new Uint8Array(30).fill(5))];
    else {
      const nl = take(5) + 257, nd = take(5) + 1, nc = take(4) + 4, cl = new Uint8Array(19), l = new Uint8Array(nl + nd);
      for (let i = 0; i < nc; i++) cl[[16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15][i]] = take(3);
      const t = tree(cl); let i = 0, bad = false;
      while (i < nl + nd) { const s = code(t); if (s < 0 || p > b.length + 8) { bad = true; break; } if (s < 16) l[i++] = s; else { const v = s == 16 && i ? l[i - 1] : 0; for (let k = s == 16 ? 3 + take(2) : s == 17 ? 3 + take(3) : 11 + take(7); k-- && i < l.length;) l[i++] = v; } }
      if (bad) break; lit = tree(l.subarray(0, nl)); dist = tree(l.subarray(nl));
    }
    let bad = false;
    for (;;) {
      const s = code(lit);
      if (s < 0 || p > b.length + 8) { bad = true; break; }
      if (s < 256) { if (n == out.length && !room(1)) { bad = true; break; } out[n++] = s; continue; }
      if (s == 256) break;
      const L = LEN[s - 257], k = (L >> 4) + take(L & 15), d = code(dist);
      if (d < 0 || d > 29) { bad = true; break; }
      const D = DIST[d], back = D[0] + take(D[1]);
      if (back > n || !room(k)) { bad = true; break; }
      for (let e = n + k; n < e; n++) out[n] = out[n - back];
    }
    if (bad) break;
  }
  return out.subarray(0, n);
}

// A zip file is read by its directory, each part only when it is asked for: pictures in it cost nothing.
class Zip {
  static async open(file) {
    const z = new Zip, size = file.size, tail = Math.min(size, 65558), b = await z.bytes(file, size - tail, size); z.file = file; z.left = MAX_UNPACKED; z.parts = new Map;
    let e = b.length - 22; while (e >= 0 && !(b[e] == 80 && b[e + 1] == 75 && b[e + 2] == 5 && b[e + 3] == 6)) e--;
    if (e < 0) fail("壊れています (終わりの部分がありません)。もう一度ダウンロードするか、保存し直してください。");
    const v = new DataView(b.buffer, b.byteOffset), len = v.getUint32(e + 12, true), told = v.getUint32(e + 16, true);
    if (told == 0xffffffff) fail("対応していない種類のZIPです。");
    const shift = Math.max(0, size - tail + e - len - told), at = told + shift;  // something may have been put in front of the archive
    const d = await z.bytes(file, at, Math.min(at + len, at + 32 * MB)), w = new DataView(d.buffer);
    for (let p = 0; p + 46 <= d.length && w.getUint32(p, true) == 0x02014b50;) {
      const n = w.getUint16(p + 28, true), name = decode(d.subarray(p + 46, p + 46 + n)).replace(/\\/g, "/").replace(/^\//, "");
      z.parts.set(name, { flags: w.getUint16(p + 8, true), how: w.getUint16(p + 10, true), size: w.getUint32(p + 20, true), at: w.getUint32(p + 42, true) + shift });
      p += 46 + n + w.getUint16(p + 30, true) + w.getUint16(p + 32, true);
    }
    return z;
  }
  async bytes(file, a, b) { return new Uint8Array(await file.slice(a, b).arrayBuffer()); }
  names(re) { return [...this.parts.keys()].filter(n => re.test(n)); }
  async get(name, max = MAX_XML) {
    const e = this.parts.get(name) ?? this.parts.get(this.names({ test: n => n.toLowerCase() == name.toLowerCase() })[0]);
    if (!e) return null;
    if (e.flags & 1) fail("パスワードで保護されています。");
    const h = await this.bytes(this.file, e.at, e.at + 30); if (h.length < 30 || h[0] != 80) return null;
    const from = e.at + 30 + (h[26] | h[27] << 8) + (h[28] | h[29] << 8), raw = this.file.slice(from, from + e.size);
    max = Math.min(max, this.left); let out;
    if (e.how == 0) out = await this.bytes(raw, 0, max);
    else if (e.how == 8) out = await this.unpack(raw, max);
    else fail("対応していない圧縮方式を使っています。");
    if ((this.left -= out.length) <= 0) fail("展開すると大きくなりすぎます。");
    return out;
  }
  async unpack(raw, max) {
    const chunks = []; let n = 0;
    try {
      const r = raw.stream().pipeThrough(new DecompressionStream("deflate-raw")).getReader();
      for (;;) { const { done, value } = await r.read(); if (done) break; chunks.push(value); if ((n += value.length) >= max) { r.cancel().catch(() => {}); break; } }
    } catch { return inflate(await this.bytes(raw, 0, raw.size), max); }
    const out = new Uint8Array(Math.min(n, max)); let p = 0;
    for (const c of chunks) { out.set(c.subarray(0, out.length - p), p); p += c.length; if (p >= out.length) break; }
    return out;
  }
  async xml(name) { const b = await this.get(name, MAX_TREE); this.cut ||= b?.length == MAX_TREE; return b && parse(plainText(b)); }
}

// --- XML and HTML: a tree of {n: name without prefix, a: attributes, c: children}, tolerant of anything
const NAMED = {}; "nbsp=\u00a0 iexcl=¡ cent=¢ pound=£ curren=¤ yen=¥ brvbar=¦ sect=§ uml=¨ copy=© ordf=ª laquo=« not=¬ shy= reg=® macr=¯ deg=° plusmn=± sup2=² sup3=³ acute=´ micro=µ para=¶ middot=· cedil=¸ sup1=¹ ordm=º raquo=» frac14=¼ frac12=½ frac34=¾ iquest=¿ times=× divide=÷ szlig=ß aelig=æ AElig=Æ oslash=ø Oslash=Ø eth=ð ETH=Ð thorn=þ THORN=Þ oelig=œ OElig=Œ euro=€ trade=™ hellip=… mdash=— ndash=– lsquo=‘ rsquo=’ sbquo=‚ ldquo=“ rdquo=” bdquo=„ dagger=† Dagger=‡ bull=• prime=′ Prime=″ lsaquo=‹ rsaquo=› larr=← uarr=↑ rarr=→ darr=↓ harr=↔ rArr=⇒ hArr=⇔ minus=− infin=∞ asymp=≈ ne=≠ le=≤ ge=≥ sum=∑ prod=∏ radic=√ part=∂ int=∫ isin=∈ cap=∩ cup=∪ sub=⊂ sup=⊃ sube=⊆ supe=⊇ and=∧ or=∨ forall=∀ exist=∃ empty=∅ nabla=∇ there4=∴ sdot=⋅ loz=◊ spades=♠ clubs=♣ hearts=♥ diams=♦ permil=‰ ensp=\u2002 emsp=\u2003 thinsp=\u2009 zwnj= zwj= lrm= rlm= check=✓ amp=& lt=< gt=> quot=\" apos='".split(" ").forEach(e => { const i = e.indexOf("="); NAMED[e.slice(0, i)] = e.slice(i + 1); });
"Alpha Beta Gamma Delta Epsilon Zeta Eta Theta Iota Kappa Lambda Mu Nu Xi Omicron Pi Rho Sigmaf Sigma Tau Upsilon Phi Chi Psi Omega".split(" ").forEach((g, i) => { if (i != 17) NAMED[g] = String.fromCharCode(0x391 + i); NAMED[g.toLowerCase()] = String.fromCharCode(0x3b1 + i); });
const MARKS = { grave: "\u0300", acute: "\u0301", circ: "\u0302", tilde: "\u0303", uml: "\u0308", ring: "\u030a", caron: "\u030c", cedil: "\u0327" };
const char = n => n > 0 && n < 0x110000 && (n < 0xd800 || n > 0xdfff) ? String.fromCodePoint(n) : "";
const entities = s => s.includes("&") ? s.replace(/&(?:#x([\da-f]{1,6})|#(\d{1,7})|([a-z]\w{1,9}));?/gi, (all, x, d, n) => x ? char(parseInt(x, 16)) : d ? (d > 127 && d < 160 ? decode(Uint8Array.of(d), "windows-1252") : char(+d)) : NAMED[n] ?? (MARKS[n.slice(1)] ? (n[0] + MARKS[n.slice(1)]).normalize("NFC") : all)) : s;
const attributes = s => { const a = {}; for (const m of s.matchAll(/([^\s=/"'<>]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'>]+)))?/g)) { const v = entities(m[2] ?? m[3] ?? m[4] ?? ""), k = m[1]; a[k] = v; const i = k.indexOf(":"); if (i > 0) a[k.slice(i + 1)] ??= v; } return a; };
class Node {
  constructor(n, raw) { this.n = n; this.raw = raw; this.c = []; }
  get a() { return this.at ??= this.raw ? attributes(this.raw) : {}; }
  kid(...path) { let e = this; for (const n of path) if (!(e = e.c.find(k => k.n == n))) return; return e; }
  kids(n) { return this.c.filter(k => k.n == n); }
  *all(n) { for (const stack = [this]; stack.length;) { const e = stack.pop(); if (e.n == n) yield e; else if (e.c) for (let i = e.c.length; i--;) if (e.c[i].n) stack.push(e.c[i]); } }
  get text() { let s = ""; for (const k of this.c) s += k.n ? k.text : k; return s; }
}
const VOID = /^(area|base|br|col|embed|hr|img|input|link|meta|param|source|track|wbr)$/, RAW = /^(script|style|noscript|template|title|textarea|svg|iframe|object)$/;
const CLOSES = { li: /^(li)$/, dt: /^(dt|dd)$/, dd: /^(dt|dd)$/, tr: /^(tr|td|th)$/, td: /^(td|th)$/, th: /^(td|th)$/, option: /^option$/, p: /^p$/ }, BLOCK = /^(address|article|aside|blockquote|center|div|dl|fieldset|figure|footer|form|h[1-6]|header|hr|main|nav|ol|p|pre|section|table|ul)$/;
function parse(s, html) {
  const top = new Node("", ""), open = [top]; let p = 0;
  const text = (a, b) => { if (b > a) { const t = entities(s.slice(a, b)); if (t) open.at(-1).c.push(t); } };
  while (p < s.length) {
    let i = s.indexOf("<", p);
    if (i < 0) { text(p, s.length); break; }
    const c = s.charCodeAt(i + 1);
    if (html && !/[a-z/!?]/i.test(s[i + 1] ?? "")) { text(p, i + 1); p = i + 1; continue; }
    text(p, i);
    if (c == 33) {
      if (s.startsWith("<!--", i)) { p = s.indexOf("-->", i + 4); p = p < 0 ? s.length : p + 3; }
      else if (s.startsWith("<![CDATA[", i)) { let e = s.indexOf("]]>", i); if (e < 0) e = s.length; if (e > i + 9) open.at(-1).c.push(s.slice(i + 9, e)); p = e + 3; }
      else { p = s.indexOf(">", i); p = p < 0 ? s.length : p + 1; }
      continue;
    }
    if (c == 63) { p = s.indexOf(">", i); p = p < 0 ? s.length : p + 1; continue; }
    let e = i + 1; for (let q = 0; e < s.length; e++) { const k = s.charCodeAt(e); if (q) { if (k == q) q = 0; } else if (k == 62) break; else if ((k == 34 || k == 39) && s.charCodeAt(e - 1) == 61) q = k; }
    let a = i + (c == 47 ? 2 : 1), z = a; while (z < e && !/[\s/>]/.test(s[z])) z++;
    let n = s.slice(a, z); const colon = n.indexOf(":"); if (colon >= 0) n = n.slice(colon + 1); if (html) n = n.toLowerCase();
    p = e + 1;
    if (c == 47) { for (let k = open.length; --k > 0 && k > open.length - 64;) if (open[k].n == n) { open.length = k; break; } continue; }
    const single = s.charCodeAt(e - 1) == 47, node = new Node(n, s.slice(z, single ? e - 1 : e));
    if (html) {
      const shut = CLOSES[n] ?? (BLOCK.test(n) ? CLOSES.p : null);
      if (shut) for (let k = open.length; --k > 0;) { if (shut.test(open[k].n)) { open.length = k; if (n != "tr") break; } else if (/^(ul|ol|dl|table|div|section|article|body|select|button)$/.test(open[k].n)) break; }
      if (n == "p" && BLOCK.test(open.at(-1).n) && open.at(-1).n == "p") open.pop();
    }
    open.at(-1).c.push(node);
    if (single && !html || html && VOID.test(n)) continue;
    if (html && RAW.test(n) && !single) { const re = new RegExp(`</${n}\\s*>`, "gi"); re.lastIndex = p; const m = re.exec(s); if (/^(title|textarea)$/.test(n)) node.c.push(entities(s.slice(p, m ? m.index : p + 1e4))); p = m ? re.lastIndex : n == "svg" || !m ? p : s.length; continue; }
    if (open.length < 512) open.push(node);
  }
  return top;
}

// --- Office files: what each part of the archive says, in the order of the document
const relations = async (z, part) => {
  const cut = part.lastIndexOf("/") + 1, x = await z.xml(part.slice(0, cut) + "_rels/" + part.slice(cut) + ".rels"), all = [];
  for (const r of x?.all("Relationship") ?? []) if (r.a.TargetMode != "External") all.push({ id: r.a.Id, type: r.a.Type?.split("/").pop(), to: place(part, r.a.Target ?? "") });
  return { all, id: i => all.find(r => r.id == i)?.to, type: t => all.filter(r => r.type == t).map(r => r.to) };
};
const place = (from, to) => { const out = to.startsWith("/") ? [] : from.split("/").slice(0, -1); for (const s of to.split("#")[0].split("/")) if (s == "..") out.pop(); else if (s && s != ".") out.push(s); return out.join("/"); };
async function office(z, progress) {
  const kind = z.parts.has("mimetype") ? latin(await z.get("mimetype")).trim() : "";
  if (kind.includes("epub") || z.parts.has("META-INF/container.xml")) return epub(z, progress);
  if (kind.includes("opendocument")) return odf(z);
  const main = [...(await relations(z, "")).type("officeDocument"), ...z.names(/^(word\/document|xl\/workbook|ppt\/presentation)\d*\.xml$/)].find(n => z.parts.has(n)) ?? "";
  if (/\.bin$/.test(main)) fail(".xlsb形式です。Excelで.xlsxとして保存し直すと読めます。");
  const type = /wordprocessingml|\/word\//.test("/" + main) ? word : /\/xl\//.test("/" + main) ? excel : /\/ppt\//.test("/" + main) ? slides : null;
  if (type && z.parts.has(main)) return type(z, main, progress);
  if (z.parts.has("content.xml")) return odf(z);
  const list = [...z.parts.keys()].filter(n => !n.endsWith("/")).slice(0, 12);
  if (z.names(/^Index\/|\.iwa$/)[0]) fail("AppleのPages、Numbers、Keynoteの形式です。PDFかWord、Excelの形式で書き出すと読めます。");
  fail(`ZIPファイルです。中のファイルを取り出してから追加してください。${list.length ? "入っているもの: " + list.join("、") : ""}`);
}

// Numbers of lists and headings, which Word does not store as text
const ROMAN = n => [[1000, "M"], [900, "CM"], [500, "D"], [400, "CD"], [100, "C"], [90, "XC"], [50, "L"], [40, "XL"], [10, "X"], [9, "IX"], [5, "V"], [4, "IV"], [1, "I"]].reduce((s, [v, r]) => { while (n >= v) s += r, n -= v; return s; }, "");
const KANJI = n => n > 9999 ? String(n) : [[1000, "千"], [100, "百"], [10, "十"], [1, ""]].reduce((s, [v, k]) => { const d = n / v | 0; n %= v; return s + (d ? (d > 1 || v == 1 ? "一二三四五六七八九"[d - 1] : "") + k : ""); }, "") || "〇";
const wide = s => String(s).replace(/[!-~]/g, c => String.fromCharCode(c.charCodeAt(0) + 0xfee0)), pick = (s, n) => s[(n - 1) % s.length];
const LETTER = n => pick("ABCDEFGHIJKLMNOPQRSTUVWXYZ", n).repeat(Math.min(9, Math.ceil(n / 26)));
const COUNT = {
  decimalZero: n => String(n).padStart(2, "0"), decimalFullWidth: wide, decimalFullWidth2: wide, upperRoman: ROMAN, lowerRoman: n => ROMAN(n).toLowerCase(), upperLetter: LETTER, lowerLetter: n => LETTER(n).toLowerCase(),
  decimalEnclosedCircle: n => n <= 20 ? String.fromCharCode(0x245f + n) : `(${n})`, decimalEnclosedCircleChinese: n => COUNT.decimalEnclosedCircle(n), decimalEnclosedParen: n => `(${n})`, decimalEnclosedFullstop: n => n + ".",
  aiueo: n => pick("アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヲン", n), aiueoFullWidth: n => COUNT.aiueo(n), iroha: n => pick("イロハニホヘトチリヌルヲワカヨタレソツネナラムウヰノオクヤマケフコエテアサキユメミシヱヒモセスン", n), irohaFullWidth: n => COUNT.iroha(n),
  japaneseCounting: KANJI, chineseCounting: KANJI, taiwaneseCounting: KANJI, japaneseLegal: KANJI, chineseCountingThousand: KANJI, japaneseDigitalTenThousand: n => String(n).replace(/\d/g, d => "〇一二三四五六七八九"[d]), ideographDigital: n => COUNT.japaneseDigitalTenThousand(n),
  ideographTraditional: n => pick("甲乙丙丁戊己庚辛壬癸", n), ideographZodiac: n => pick("子丑寅卯辰巳午未申酉戌亥", n), ideographEnclosedCircle: n => n <= 10 ? String.fromCharCode(0x327f + n) : `(${n})`, none: () => "",
};
// Fonts that draw signs in the place of letters
const DINGS = {}; "l●n■m❍o□p❐q❑r❒s⬧t⧫u◆v❖w⬥F☞J☺ü✔û✘þ☑ý☒¨☐§▪Ø➢à→ß←á↑â↓è➔Ÿ•ž·«★¡○¤◉".match(/../gu).forEach(m => { DINGS[m[0].charCodeAt(0)] = m[1]; });
DINGS[0x9f] = "•"; DINGS[0x9e] = "·"; for (let i = 0; i < 10; i++) DINGS[0x81 + i] = String.fromCharCode(0x2460 + i), DINGS[0x8c + i] = String.fromCharCode(0x2776 + i);
const SYMBOL = " !∀#∃%&∋()∗+,−./0123456789:;<=>?≅ΑΒΧΔΕΦΓΗΙϑΚΛΜΝΟΠΘΡΣΤΥςΩΞΨΖ[∴]⊥_‾αβχδεφγηιϕκλμνοπθρστυϖωξψζ{|}∼" + " ".repeat(33) + "€ϒ′≤⁄∞ƒ♣♦♥♠↔←↑→↓°±″≥×∝∂•÷≠≡≈…│─↵ℵℑℜ℘⊗⊕∅∩∪⊃⊇⊄⊂⊆∈∉∠∇®©™∏√⋅¬∧∨⇔⇐⇑⇒⇓◊〈®©™∑⎛⎜⎝⎡⎢⎣⎧⎨⎩⎪ 〉∫⌠⎮⌡⎞⎟⎠⎤⎥⎦⎫⎬⎭";
const sign = (font, code) => { code &= 255; return /wing|webdings/i.test(font) ? DINGS[code] ?? "•" : /symbol/i.test(font) ? SYMBOL[code - 32] ?? "" : code > 31 ? decode(Uint8Array.of(code), "windows-1252") : ""; };

const math = e => {
  const g = (n, k = e.kid(n)) => k ? math(k) : "", wrap = s => /^.?$|^[\w.]+$/u.test(s) ? s : `(${s})`, v = (p, n, d) => e.kid(p, n)?.a.val ?? d;
  switch (e.n) {
    case "f": return `${wrap(g("num"))}/${wrap(g("den"))}`;
    case "sSup": return g("e") + "^" + wrap(g("sup"));
    case "sSub": return g("e") + "_" + wrap(g("sub"));
    case "sSubSup": return g("e") + "_" + wrap(g("sub")) + "^" + wrap(g("sup"));
    case "rad": return "√" + (g("deg") && `[${g("deg")}]`) + `(${g("e")})`;
    case "nary": return v("naryPr", "chr", "∫") + (g("sub") && "_" + wrap(g("sub"))) + (g("sup") && "^" + wrap(g("sup"))) + " " + g("e");
    case "d": return v("dPr", "begChr", "(") + e.kids("e").map(math).join(v("dPr", "sepChr", "|")) + v("dPr", "endChr", ")");
    case "m": return e.kids("mr").map(r => r.kids("e").map(math).join(", ")).join("; ");
    case "eqArr": return e.kids("e").map(math).join("\n");
    case "t": return e.text;
  }
  return e.c.map(k => k.n ? /Pr$/.test(k.n) ? "" : math(k) : "").join("");
};

async function word(z, main, progress) {
  const doc = await z.xml(main); if (!doc) fail("壊れています (本文がありません)。");
  const rel = await relations(z, main), part = async t => { const p = rel.type(t)[0]; return p && z.xml(p); };
  const styles = {}, levels = {}, nums = {}, notes = {}, used = [];
  for (const s of (await part("styles"))?.all("style") ?? []) styles[s.a.styleId] = { name: s.kid("name")?.a.val ?? "", on: s.kid("basedOn")?.a.val, out: s.kid("pPr", "outlineLvl")?.a.val, num: s.kid("pPr", "numPr") };
  const numbering = await part("numbering"), abstract = {}, links = {};
  for (const a of numbering?.all("abstractNum") ?? []) {
    const id = a.a.abstractNumId, link = a.kid("numStyleLink")?.a.val; if (link) links[id] = link;
    abstract[id] = Object.fromEntries(a.kids("lvl").map(l => [l.a.ilvl, { start: +(l.kid("start")?.a.val ?? 0), fmt: l.kid("numFmt")?.a.val ?? "decimal", text: l.kid("lvlText")?.a.val ?? "" }]));
  }
  for (const n of numbering?.all("num") ?? []) if (n.a.numId) nums[n.a.numId] = { on: n.kid("abstractNumId")?.a.val, start: Object.fromEntries(n.kids("lvlOverride").map(o => [o.a.ilvl, o.kid("startOverride")?.a.val])) };
  for (const t of ["footnotes", "endnotes"]) for (const n of (await part(t))?.c.find(x => x.n)?.c ?? []) if (n.n && !/separator/i.test(n.a.type ?? "")) notes[n.n + n.a.id] = n;
  const chain = (id, key) => { for (let i = 0, s; i < 12 && (s = styles[id]); id = s.on, i++) if (s[key] != null) return s[key]; };
  const count = {}, begun = new Set;
  const number = (num, lvl) => {
    const n = nums[num]; if (!n) return "";
    let on = n.on; if (links[on]) on = nums[chain(links[on], "num")?.kid("numId")?.a.val]?.on ?? on;
    const L = abstract[on], l = L?.[lvl]; if (!l) return "";
    if (l.fmt == "bullet") return "  ".repeat(lvl) + "- ";
    const c = levels[on] ??= {}; if (n.start[lvl] != null && !begun.has(num + "/" + lvl)) begun.add(num + "/" + lvl), delete c[lvl];
    c[lvl] = c[lvl] == null ? +(n.start[lvl] ?? l.start) : c[lvl] + 1; for (const k in c) if (k > lvl) delete c[k];
    const s = l.text.replace(/%(\d)/g, (_, d) => { const i = d - 1, f = L[i]; return f ? (COUNT[f.fmt] ?? String)(c[i] ??= f.start) : ""; }).trim();
    return s && s + " ";
  };
  const line = (e, boxes) => {
    let s = "";
    for (const k of e.c) switch (k.n) {
      case undefined: case "pPr": case "rPr": case "del": case "moveFrom": case "instrText": case "delText": case "sdtPr": case "rt": break;
      case "r": if (k.kid("rPr", "vanish") && !/^(0|false)$/.test(k.kid("rPr", "vanish").a.val ?? "")) break; { const t = line(k, boxes); s += k.kid("rPr", "vertAlign")?.a.val == "superscript" ? raised(s, t) : t; } break;
      case "t": s += k.text; break;
      case "tab": case "ptab": s += "\t"; break;
      case "br": case "cr": s += "\n"; break;
      case "noBreakHyphen": s += "-"; break;
      case "sym": s += sign(k.a.font ?? "", parseInt(k.a.char, 16)); break;
      case "footnoteReference": case "endnoteReference": { const id = k.n.replace("Reference", "") + k.a.id; if (notes[id] && !used.includes(id)) used.push(id); if (notes[id]) s += `[^${used.indexOf(id) + 1}]`; break; }
      case "ruby": { const b = line(k.kid("rubyBase") ?? k, boxes), r = k.kid("rt") ? line(k.kid("rt"), boxes) : ""; s += r ? `${b}（${r}）` : b; break; }
      case "oMath": s += math(k); break;
      case "checkBox": s += k.kid("checked") ?? k.kid("default")?.a.val == 1 ? "☑" : "☐"; break;
      case "AlternateContent": { const c = k.kid("Choice"), f = k.kid("Fallback"); s += line(c?.c.length ? c : f ?? k, boxes); break; }
      case "txbxContent": boxes.push(blocks(k)); break;
      default: s += line(k, boxes);
    }
    return s;
  };
  const paragraph = p => {
    const pr = p.kid("pPr"), style = pr?.kid("pStyle")?.a.val, boxes = [], np = pr?.kid("numPr"), sp = chain(style, "num"), num = (np?.kid("numId") ?? sp?.kid("numId"))?.a.val;
    const out = pr?.kid("outlineLvl")?.a.val ?? chain(style, "out") ?? (/^(?:heading|見出し) ?(\d)/i.exec(styles[style]?.name ?? "")?.[1] ?? 10) - 1, title = /^title$|^表題$/i.test(styles[style]?.name ?? "");
    const lvl = +((np?.kid("ilvl") ?? sp?.kid("ilvl"))?.a.val ?? 0), t = line(p, boxes).trim(), mark = t && num && num != "0" ? number(num, lvl) : "";
    const level = title ? 1 : +out + 1, h = t && level < 7 ? "#".repeat(level) + " " : "";
    return [h + mark + t, ...boxes].filter(x => x.trim()).join("\n");
  };
  const table = t => {
    const rows = [];
    for (const r of rowsOf(t, "tr")) {
      if (r.kid("trPr", "del")) continue;
      const cells = Array(+(r.kid("trPr", "gridBefore")?.a.val ?? 0) || 0).fill("");
      for (const c of rowsOf(r, "tc")) { const m = c.kid("tcPr", "vMerge"); cells.push(m && m.a.val != "restart" ? "" : blocks(c)); for (let i = Math.min(64, +(c.kid("tcPr", "gridSpan")?.a.val ?? 1)); --i > 0;) cells.push(""); }
      rows.push(cells);
    }
    return grid(rows);
  };
  const blocks = e => {
    const out = [];
    for (const k of e.c) if (k.n == "p") out.push(paragraph(k)); else if (k.n == "tbl") out.push("\n" + table(k) + "\n"); else if (/^(sdt|sdtContent|ins|moveTo|customXml|smartTag|Choice)$/.test(k.n)) out.push(blocks(k)); else if (k.n == "AlternateContent") out.push(blocks(k.kid("Choice") ?? k)); else if (k.n == "altChunk") out.push(""); else if (k.n == "oMathPara") out.push(math(k));
    return out.join("\n");
  };
  progress(.5); await breathe();
  let text = blocks([...doc.all("body")][0] ?? doc).replace(/\n{3,}/g, "\n\n");
  for (let i = 0; i < used.length; i++) text += `${i ? "" : "\n"}\n[^${i + 1}]: ${blocks(notes[used[i]]).trim().replace(/\n+/g, " ")}`;
  return text;
}
const raised = (s, t) => (/^[-−+\dn]{1,4}$/.test(t) && /[\w)\]]$/.test(s) ? "^" : "") + t;  // m^2
const rowsOf = (e, n) => e.c.flatMap(k => k.n == n ? [k] : /^(sdt|sdtContent|ins|moveTo|customXml|table-rows|table-header-rows|table-row-group|thead|tbody|tfoot)$/.test(k.n) ? rowsOf(k, n) : []);
// A table: columns that are empty everywhere go; one with a single column was only a frame around text.
const grid = rows => {
  const used = []; for (const r of rows) r.forEach((c, i) => { if (String(c).trim()) used[i] = true; });
  const w = used.filter(x => x).length; if (w < 2) return rows.map(r => r.join("").trim()).filter(x => x).join("\n");
  return rows.map(r => row(r.filter((_, i) => used[i]))).filter(x => x).join("\n");
};

// --- Excel
const FORMATS = { 1: "0", 2: "0.00", 3: "#,##0", 4: "#,##0.00", 9: "0%", 10: "0.00%", 11: "0.00E+00", 12: "# ?/?", 13: "# ??/??", 14: "yyyy/m/d", 15: "d-mmm-yy", 16: "d-mmm", 17: "mmm-yy", 18: "h:mm AM/PM", 19: "h:mm:ss AM/PM", 20: "h:mm", 21: "h:mm:ss", 22: "yyyy/m/d h:mm",
  27: "ge.m.d", 28: 'ggge"年"m"月"d"日"', 30: "m/d/yy", 31: 'yyyy"年"m"月"d"日"', 32: 'h"時"mm"分"', 33: 'h"時"mm"分"ss"秒"', 34: 'yyyy"年"m"月"', 35: 'm"月"d"日"', 37: "#,##0;-#,##0", 38: "#,##0;-#,##0", 39: "#,##0.00;-#,##0.00", 40: "#,##0.00;-#,##0.00", 41: "#,##0", 42: "¥#,##0", 43: "#,##0.00", 44: "¥#,##0.00", 45: "mm:ss", 46: "[h]:mm:ss", 47: "mm:ss.0", 48: "##0.0E+0" };
Object.assign(FORMATS, { 5: "¥#,##0;¥-#,##0", 6: "¥#,##0;¥-#,##0", 7: "¥#,##0.00;¥-#,##0.00", 8: "¥#,##0.00;¥-#,##0.00", 29: FORMATS[28], 36: FORMATS[27], 50: FORMATS[27], 51: FORMATS[28], 52: FORMATS[34], 53: FORMATS[35], 54: FORMATS[28], 55: FORMATS[34], 56: FORMATS[35], 57: FORMATS[27], 58: FORMATS[28] });
const general = v => Number.isInteger(v) && Math.abs(v) < 1e15 ? String(v) : String(+v.toPrecision(Math.abs(v) < 1 ? 10 : 11)).replace(/e([+-])(\d+)/, (_, s, n) => "E" + s + n.padStart(2, "0"));
const compiled = new Map;
const compile = f => {
  if (compiled.has(f)) return compiled.get(f);
  const parts = [[]];
  for (const m of f.matchAll(/"([^"]*)"?|\\(.)|_.|\*.|\[([^\]]*)\]|;|AM\/PM|A\/P|General|G\/標準|[Ee][+-]|y+|m+|d+|a{3,}|g+|e+|h+|s+(?:\.0+)?|[0#?]+|[^]/gi)) {
    const t = m[0], p = parts.at(-1), c = t[0].toLowerCase();
    if (t == ";") { parts.push([]); continue; }
    if (m[3] != null) { const b = m[3]; if (/^[hms]+$/i.test(b)) p.push({ k: "all" + b[0].toLowerCase(), t: b }), p.date = true; else if (/^[<>=]/.test(b)) p.when = /^([<>=]+)\s*(-?[\d.]+)/.exec(b); else if (b[0] == "$") p.push({ k: "lit", t: b.slice(1).split("-")[0] }); continue; }
    if (m[1] != null || m[2] != null) p.push({ k: "lit", t: m[1] ?? m[2] });
    else if (c == "_" || c == "*" && t.length > 1) p.push({ k: "lit", t: c == "_" ? " " : "" });
    else if (/^(general|g\/標準)$/i.test(t)) p.push({ k: "general" });
    else if (/^a(m\/pm|\/p)$/i.test(t)) p.push({ k: "ap", t }), p.date = true;
    else if (/^e[+-]$/i.test(t)) p.push({ k: "exp" }), p.exp = true;
    else if (/^[ymdhsage]/i.test(t) && (t.length > 1 || c != "a")) p.push({ k: c, t: t.toLowerCase() }), p.date = true;
    else if (/^[0#?]/.test(t)) p.push({ k: "num", t });
    else if (t == "@") p.push({ k: "text" });
    else p.push({ k: /[.,%/]/.test(t) ? t : "lit", t });
  }
  for (const p of parts) if (p.date) p.forEach((t, i) => { if (t.k != "m" || t.t.length > 2) return; const near = (d, j = i) => { while ((j += d) in p) if (/^(y|m|d|h|s|g|e|a|allh|allm|alls)$/.test(p[j].k)) return p[j].k; }; if (/h/.test(near(-1) ?? "") || /s$/.test(near(1) ?? "")) t.k = "min"; });
  compiled.set(f, parts); return parts;
};
const ERAS = [[20190501, "令和", "R", 2018], [19890108, "平成", "H", 1988], [19261225, "昭和", "S", 1925], [19120730, "大正", "T", 1911], [18680101, "明治", "M", 1867]], DAYS = "日月火水木金土", MONTHS = "January February March April May June July August September October November December".split(" "), WEEK = "Sunday Monday Tuesday Wednesday Thursday Friday Saturday".split(" ");
function shown(v, f, old) {
  if (!f || /^(general|@)$/i.test(f)) return general(v);
  const parts = compile(f); let p = parts[0], neg = v < 0;
  if (parts.some(q => q.when)) { const ok = q => { if (!q.when) return true; const [, o, n] = q.when; return o == "<" ? v < n : o == ">" ? v > n : o == "<=" ? v <= n : o == ">=" ? v >= n : o == "<>" ? v != n : v == n; }; p = parts.find(ok) ?? parts[0]; }
  else if (v < 0 && parts.length > 1) p = parts[1], neg = false; else if (v == 0 && parts.length > 2) p = parts[2];
  if (!p.length) return p == parts[0] && parts.length == 1 ? general(v) : "";
  if (p.date) {
    if (v < 0 || v > 2958466) return general(v);
    const day = old ? v + 1462 : v < 60 ? v + 1 : v, sec = p.some(t => t.k == "s" && t.t.includes(".")) ? 1000 : 1, D = new Date(Math.round((day - 25569) * 86400 * sec) * 1000 / sec);
    const y = D.getUTCFullYear(), m = D.getUTCMonth(), d = D.getUTCDate(), h = D.getUTCHours(), era = ERAS.find(e => y * 1e4 + (m + 1) * 100 + d >= e[0]) ?? [0, "", "", 0], ap = p.some(t => t.k == "ap"), two = (n, t) => String(n).padStart(Math.min(2, t.length), "0");
    return p.map(({ k, t }) => k == "y" ? t.length > 2 ? y : String(y % 100).padStart(2, "0") : k == "m" ? t.length > 2 ? MONTHS[m].slice(0, t.length == 3 ? 3 : t.length == 5 ? 1 : 20) : two(m + 1, t) : k == "d" ? t.length > 2 ? WEEK[D.getUTCDay()].slice(0, t.length == 3 ? 3 : 20) : two(d, t)
      : k == "a" ? DAYS[D.getUTCDay()] + (t.length > 3 ? "曜日" : "") : k == "g" ? t.length > 2 ? era[1] : t.length == 2 ? era[1][0] : era[2] : k == "e" ? two(y - era[3], t) : k == "h" ? two(ap ? h % 12 || 12 : h, t) : k == "min" ? two(D.getUTCMinutes(), t)
      : k == "s" ? two(D.getUTCSeconds(), t.split(".")[0]) + (t.includes(".") ? (D.getUTCMilliseconds() / 1000).toFixed(t.split(".")[1].length).slice(1) : "") : k == "ap" ? h < 12 ? t.split("/")[0] : t.split("/")[1] : k == "allh" ? Math.floor(v * 24 + 1e-9) : k == "allm" ? Math.floor(v * 1440 + 1e-9) : k == "alls" ? Math.round(v * 86400) : t ?? "").join("").trim();
  }
  if (p.some(t => t.k == "general")) return (neg ? "-" : "") + p.map(t => t.k == "general" ? general(Math.abs(v)) : t.t ?? "").join("").trim();
  let first = p.findIndex(t => t.k == "num"); if (first < 0) return (neg && !p.some(t => t.k == "lit") ? "-" : "") + p.map(t => t.k == "text" ? general(Math.abs(v)) : t.t ?? "").join("").trim();
  let last = p.findLastIndex(t => t.k == "num"), x = Math.abs(v), dot = p.findIndex(t => t.k == "."), slash = p.findIndex(t => t.k == "/"); if (dot < first && !(dot == first - 1)) dot = -1;
  for (const t of p) if (t.k == "%") x *= 100;
  for (let i = last + 1; p[i]?.k == ","; i++) x /= 1000;
  if (slash > first && slash < last) { const most = 10 ** Math.min(3, p[last].t.length) - 1, whole = Math.floor(x); let best = [0, 1]; for (let q = 1; q <= most; q++) { const n = Math.round((x - whole) * q); if (Math.abs(n / q - x + whole) < Math.abs(best[0] / best[1] - x + whole) - 1e-9) best = [n, q]; } return (neg ? "-" : "") + (best[0] == best[1] ? whole + 1 : best[0] ? (whole ? whole + " " : "") + best.join("/") : whole); }
  const digits = (a, b) => p.slice(a, b).filter(t => t.k == "num").map(t => t.t).join(""), stop = p.findIndex(t => t.k == "exp"), end = stop > 0 ? stop : p.length, frac = dot >= 0 ? digits(dot, end) : "", int = digits(0, dot >= 0 ? dot : end), least = (int.match(/0/g) ?? []).length;
  let [i, d = ""] = (stop > 0 ? x.toExponential(frac.length).split("e")[0] : x < 1e21 ? round(x, frac.length) : String(x)).split("."), k = d.length; while (k && frac[k - 1] != "0" && d[k - 1] == "0") k--; d = d.slice(0, k);
  if (stop > 0) { const e = +x.toExponential(frac.length).split("e")[1]; return (neg ? "-" : "") + i + (d && "." + d) + "E" + (e < 0 ? "-" : "+") + String(Math.abs(e)).padStart(digits(stop).length, "0"); }
  if (i == "0" && !least) i = ""; i = i.padStart(least, "0");
  const thousands = p.some((t, j) => t.k == "," && j > first && j < last && (dot < 0 || j < dot));
  let out = "", before = dot >= 0 ? dot : last + 1, left = i;
  const inner = p.slice(first, before).filter(t => t.k == "num").length > 1 && p.slice(first, before).some(t => t.k == "lit");
  if (inner) { for (let j = before; j-- > first;) { const t = p[j]; if (t.k == "num") { const n = j == first ? left.length : Math.min(left.length, t.t.length); out = left.slice(left.length - n) + out; left = left.slice(0, left.length - n); } else if (t.k == "lit") out = t.t + out; } }
  else out = thousands ? i.replace(/\B(?=(\d{3})+$)/g, ",") : i;
  const lit = (a, b) => p.slice(a, b).map(t => t.k == "lit" || t.k == "%" ? t.t : "").join("");
  if (first == dot + 1 && dot >= 0) first = dot;
  return ((neg && +x.toFixed(Math.min(20, frac.length)) ? "-" : "") + lit(0, first) + out + (d ? "." + d : "") + lit(dot >= 0 ? dot + 1 : last + 1)).trim();
}
const round = (x, n) => { n = Math.min(n, 30); const s = x.toFixed(n), t = +(+x.toPrecision(15) + (x < 1e15 ? 10 ** -n * 1e-6 : 0)); return n < 15 ? t.toFixed(n) : s; };  // 1.005 is 1.01 in Excel

async function excel(z, main, progress) {
  const MOST = 20000, book = await z.xml(main), rel = await relations(z, main), old = /^(1|true)$/.test([...book.all("workbookPr")][0]?.a.date1904 ?? ""), notes = [];
  const styles = rel.type("styles")[0] && await z.xml(rel.type("styles")[0]), own = {}; for (const f of styles?.all("numFmt") ?? []) own[f.a.numFmtId] = f.a.formatCode;
  const looks = [...styles?.all("cellXfs") ?? []][0]?.kids("xf").map(x => own[x.a.numFmtId] ?? FORMATS[x.a.numFmtId]) ?? [];
  const plainly = s => { let t = ""; for (const m of s.replace(/<(\w+:)?rPh\b[^]*?<\/(\w+:)?rPh>/g, "").matchAll(/<(?:\w+:)?t(?:\s[^>]*)?>([^<]*)</g)) t += m[1]; return entities(t).replace(/_x([\dA-F]{4})_/g, (_, h) => char(parseInt(h, 16))); };
  const strings = [], shared = rel.type("sharedStrings")[0] && await z.get(rel.type("sharedStrings")[0]);
  if (shared) for (const m of decode(shared).matchAll(/<(?:\w+:)?si(?:\s[^>]*)?(?:\/>|>([^]*?)<\/(?:\w+:)?si>)/g)) strings.push(m[1] ? plainly(m[1]) : "");
  const sheets = [...book.all("sheet")], out = []; let total = 0, done = 0;
  for (const sh of sheets) {
    progress(done++ / sheets.length); const path = rel.id(sh.a["r:id"] ?? sh.a.id), raw = path && !/chartsheets|dialogsheets/.test(path) && (!out.length || z.left > MAX_XML) && await z.get(path); if (!raw) { z.cut ||= z.left <= MAX_XML; continue; }
    const s = decode(raw), rows = [], re = /<(?:\w+:)?(?:row\b([^>]*)|c\b([^>]*))>/g; let cells = null, col = 0, size = 0, blank = 0, cut = raw.length >= MAX_XML, at = 0;
    for (let m; (m = re.exec(s));) {
      if (m[1] != null) {
        const n = +(/\br="(\d+)"/.exec(m[1])?.[1] ?? at + 1); if (rows.length && n > at + 1 && rows.at(-1).length) rows.push([]); at = n;
        if (cells && !cells.length && rows.length > 1) { rows.pop(); if (rows.at(-1).length) rows.push([]); }
        if (rows.length >= MOST || total + size > MAX_TEXT) { cut = true; break; }
        cells = []; rows.push(cells); col = 0; if (rows.length % 200 == 0) await breathe(); continue;
      }
      const a = m[2], ref = /\br="([A-Z]{1,3})\d+"/.exec(a)?.[1]; if (ref) { col = 0; for (const c of ref) col = col * 26 + c.charCodeAt(0) - 64; col--; }
      if (!a.endsWith("/") && cells) {
        const e = s.indexOf("</", re.lastIndex), next = /<\/(?:\w+:)?c>/g; next.lastIndex = e < 0 ? s.length : e; const z = next.exec(s), body = s.slice(re.lastIndex, z ? z.index : re.lastIndex + 1e5); if (z) re.lastIndex = next.lastIndex;
        const type = /\bt="(\w+)"/.exec(a)?.[1], v = /<(?:\w+:)?v(?:\s[^>]*)?>([^<]*)</.exec(body)?.[1]; let t = "";
        if (type == "inlineStr") t = plainly(body); else if (v == null) t = ""; else if (type == "s") t = strings[+v] ?? ""; else if (type == "str") t = entities(v); else if (type == "b") t = +v ? "TRUE" : "FALSE"; else if (type == "e" || type == "d") t = v;
        else if (v.trim()) { const f = looks[+(/\bs="(\d+)"/.exec(a)?.[1] ?? 0)]; t = isNaN(+v) ? v : shown(+v, f, old); }
        if (t && col < 16384) { while (cells.length < col) cells.push(""); cells[col] = t; size += t.length + 3; }
      }
      col++;
    }
    // Forms on squared paper leave most cells empty: there only what is filled in counts.
    const full = rows.filter(r => r.length), filled = full.reduce((n, r) => n + r.filter(c => c).length, 0), used = [];
    for (const r of full) r.forEach((c, i) => { if (c) used[i] = true; });
    const width = used.filter(x => x).length, sparse = width > 12 && filled < full.length * width / 5;
    let text = rows.map(r => sparse ? r.filter(c => c).map(c => c.replace(/\s*\n\s*/g, " ")).join(" | ") : row(r.filter((_, i) => used[i]))).join("\n");
    const drawing = (await relations(z, path)).type("drawing")[0], boxes = []; if (drawing) for (const b of (await z.xml(drawing))?.all("txBody") ?? []) { const t = b.kids("p").map(p => [...p.all("t")].map(t => t.text).join("")).join("\n").trim(); if (t) boxes.push(t); }
    if (boxes.length) text += "\n\n[図の中の文字]\n" + boxes.join("\n");
    if (text.trim()) out.push(`## ${sh.a.name}${/hidden/i.test(sh.a.state ?? "") ? " (非表示のシート)" : ""}\n${text.trim()}`);
    if (cut) notes.push(`シート「${sh.a.name}」は大きいため、はじめの${rows.length}行だけを読みました。`);
    total += text.length; if (total > MAX_TEXT) { if (done < sheets.length) notes.push(`${sheets.length}枚のシートのうち、はじめの${done}枚だけを読みました。`); break; }
  }
  return { text: out.join("\n\n"), note: notes.join(" ") };
}

// --- PowerPoint: the title first, the rest from top to bottom
async function slides(z, main, progress) {
  const show = await z.xml(main), rel = await relations(z, main), out = [], list = [...show.all("sldId")].map(s => rel.id(s.a["r:id"])).filter(x => x); if (!list.length) list.push(...z.names(/^ppt\/slides\/slide\d+\.xml$/));
  const para = p => { let s = ""; for (const k of p.c) s += k.n == "r" || k.n == "fld" ? k.kid("t")?.text ?? "" : k.n == "br" ? "\n" : k.n == "AlternateContent" || k.n == "m" ? math(k.kid("Choice") ?? k) : ""; const l = +(p.kid("pPr")?.a.lvl ?? 0); return s.trim() && (l ? "  ".repeat(l) + "- " : "") + s.trim(); };
  const body = b => b.kids("p").map(para).filter(x => x).join("\n");
  const shapes = async (tree, r) => {
    const items = [];
    for (const [i, e] of tree.c.entries()) if (e.n) {
      let k = e; if (k.n == "AlternateContent") k = (k.kid("Choice")?.c ?? k.kid("Fallback")?.c ?? []).find(x => x.n) ?? k;
      const ph = k.kid("nvSpPr", "nvPr", "ph"), off = (k.kid("spPr", "xfrm") ?? k.kid("grpSpPr", "xfrm") ?? k.kid("xfrm"))?.kid("off"); let t = "";
      if (/^(ftr|dt|sldNum)$/.test(ph?.a.type)) continue;
      if (k.n == "sp") { const b = k.kid("txBody"); t = b ? body(b) : ""; }
      else if (k.n == "grpSp") t = await shapes(k, r);
      else if (k.n == "graphicFrame") for (const g of k.all("graphicData")) for (const x of g.c) {
        if (x.n == "tbl") t += grid(x.kids("tr").map(tr => tr.kids("tc").map(c => c.a.hMerge || c.a.vMerge ? "" : c.kid("txBody") ? body(c.kid("txBody")) : "")));
        else if (x.n == "chart") t += chart(await z.xml(r.id(x.a["r:id"] ?? x.a.id) ?? ""));
        else if (x.n == "relIds") { const d = await z.xml(r.id(x.a["r:dm"] ?? x.a.dm) ?? ""); for (const p of d?.all("pt") ?? []) { const b = p.kid("t"), s = b ? body(b) : ""; if (s) t += "- " + s.replace(/\n/g, " ") + "\n"; } }
      }
      if (t.trim()) items.push({ t: t.trim(), title: /title/i.test(ph?.a.type ?? ""), i, y: off ? +off.a.y : null, x: off ? +off.a.x : 0 });
    }
    let y = 0; for (const e of items) y = e.y ??= y;  // no place of its own: it stays after the one before
    items.sort((a, b) => b.title - a.title || (Math.abs(a.y - b.y) > 2e5 ? a.y - b.y : a.x - b.x || a.i - b.i));
    return items.map(e => e.title ? "# " + e.t.replace(/\s*\n\s*/g, " ") : e.t).join("\n");
  };
  for (let i = 0; i < list.length; i++) {
    progress(i / list.length); await breathe();
    const s = await z.xml(list[i]); if (!s) continue;
    const r = await relations(z, list[i]), t = await shapes([...s.all("spTree")][0] ?? s, r), hidden = /^(0|false)$/.test([...s.all("sld")][0]?.a.show ?? ""); let note = "";
    const n = r.type("notesSlide")[0] && await z.xml(r.type("notesSlide")[0]); for (const sp of n?.all("sp") ?? []) if (sp.kid("nvSpPr", "nvPr", "ph")?.a.type == "body" && sp.kid("txBody")) note += body(sp.kid("txBody"));
    if (t || note) out.push(`[スライド ${i + 1}${hidden ? " (非表示)" : ""}]\n${t}${note && `\n(ノート) ${note}`}`);
  }
  return { text: out.join("\n\n"), pages: list.length };
}
const chart = x => {
  if (!x) return ""; const cache = e => { const v = []; for (const p of e?.all("pt") ?? []) v[+p.a.idx] = p.kid("v")?.text ?? ""; return v; }, all = [...x.all("ser")]; if (!all.length) return "";
  const cat = cache(all[0].kid("cat") ?? all[0].kid("xVal")), title = [...x.all("title")][0], columns = all.map(s => cache(s.kid("val") ?? s.kid("yVal")));
  return `(グラフ) ${title ? [...title.all("t")].map(t => t.text).join("") : ""}\n` + grid([["", ...all.map(s => cache(s.kid("tx")).join(" "))], ...Array.from({ length: Math.min(500, Math.max(cat.length, ...columns.map(c => c.length))) }, (_, i) => [cat[i] ?? "", ...columns.map(c => c[i] ?? "")])]) + "\n";
};

// --- OpenDocument
async function odf(z) {
  if ((await z.get("META-INF/manifest.xml").then(b => b && latin(b)))?.includes("encryption-data")) fail("パスワードで保護されています。");
  const doc = await z.xml("content.xml"), notes = [], cut = [], numbered = {}; if (!doc) fail("壊れています (本文がありません)。");
  for (const d of [await z.xml("styles.xml"), doc]) if (d) for (const l of d.all("list-style")) numbered[l.a.name] = l.c.filter(k => k.n == "list-level-style-number" && k.a["num-format"]).map(k => +k.a.level);
  const hidden = new Set([...doc.all("style")].filter(s => s.kid("table-properties")?.a.display == "false").map(s => s.a.name));
  const line = e => { let s = ""; for (const k of e.c) s += !k.n ? k.replace(/\s+/g, " ") : k.n == "s" ? " ".repeat(Math.min(99, +(k.a.c ?? 1))) : k.n == "tab" ? "\t" : k.n == "line-break" ? "\n" : k.n == "note" ? (notes.push(blocks(k.kid("note-body") ?? k).trim().replace(/\n+/g, " ")), `[^${notes.length}]`) : k.n == "ruby" ? `${line(k.kid("ruby-base") ?? k)}（${k.kid("ruby-text")?.text ?? ""}）` : /^(annotation|annotation-end|tracked-changes|page-number)$/.test(k.n) ? "" : /^(frame|custom-shape|text-box|list|table|g|p|h)$/.test(k.n) ? "\n" + blocks({ c: [k] }) + "\n" : line(k); return s; };
  const table = t => {
    const rows = []; let left = 20000;
    for (const r of rowsOf(t, "table-row")) {
      const cells = []; for (const c of r.c) if (/table-cell$/.test(c.n)) { const v = c.n[0] == "c" ? "" : blocks(c).trim(); for (let i = Math.min(v ? 256 : 1024, +(c.a["number-columns-repeated"] ?? 1)); i-- > 0;) cells.push(v); }
      while (cells.length && !cells.at(-1)) cells.pop(); const some = cells.length;
      for (let i = Math.min(some ? 1000 : 1, +(r.a["number-rows-repeated"] ?? 1)); i-- > 0 && left-- > 0;) rows.push(cells);
    }
    if (left <= 0) cut.push(`表「${t.a.name}」は大きいため、はじめの${rows.length}行だけを読みました。`);
    return grid(rows);
  };
  const blocks = (e, depth = 0, style) => {
    let s = "", n = 0;
    for (const k of e.c) if (!k.n || /^(tracked-changes|annotation|forms|sequence-decls|variable-decls|user-field-decls|settings)$/.test(k.n)) continue;
      else if (k.n == "h") s += "#".repeat(Math.min(6, +(k.a["outline-level"] ?? 1))) + " " + line(k).trim() + "\n"; else if (k.n == "p") s += line(k) + "\n"; else if (k.n == "list") s += blocks(k, depth + 1, k.a["style-name"] ?? style);
      else if (k.n == "list-item" || k.n == "list-header") { const t = blocks(k, depth, style); s += k.c.find(x => x.n)?.n == "list" ? t : "  ".repeat(Math.max(0, depth - 1)) + (numbered[style]?.includes(depth) ? `${++n}. ` : "- ") + t.trimStart(); }
      else if (k.n == "frame" && k.a.class == "title") { const t = blocks(k).trim().replace(/\s*\n\s*/g, " "); if (t) s += `# ${t}\n`; } else if (k.n == "table") s += (e.n == "spreadsheet" ? `\n## ${k.a.name}${hidden.has(k.a["style-name"]) ? " (非表示のシート)" : ""}\n` : "\n") + table(k) + "\n\n";
      else if (k.n == "page") s += `\n[スライド ${k.a.name?.replace(/^page/, "") ?? ""}]\n` + blocks(k); else if (k.n == "notes") { const t = blocks(k).trim(); if (t) s += "(ノート) " + t + "\n"; } else s += blocks(k, depth, style);
    return s;
  };
  const text = blocks([...doc.all("body")][0] ?? doc); return { text: text + notes.map((n, i) => `${i ? "" : "\n"}[^${i + 1}]: ${n}`).join("\n"), note: cut.join(" ") };
}

// --- HTML: the main part, without navigation; EPUB is a book of such pages.
function page(s, title = true) {
  const top = parse(s, true), first = n => [...top.all(n)], body = first("body")[0] ?? top, size = e => e.text.replace(/\s+/g, "").length;
  let main = first("main")[0] ?? (first("article").length == 1 ? first("article")[0] : body); if (main != body && size(main) < Math.min(400, size(body) / 4)) main = body;
  const walk = (e, list) => {
    let t = "";
    for (const k of e.c) {
      if (!k.n) { t += k.replace(/[ \t\r\n\f]+/g, " "); continue; }
      if (/^(script|style|noscript|template|head|title|nav|aside|svg|iframe|object|select|button|canvas|video|audio|rp)$/.test(k.n) || k.n == "footer" && main == body || k.raw && /\shidden\b|display:\s*none|aria-hidden\s*=\s*"?true|\brole\s*=\s*"?(navigation|menu|search|dialog)|\bclass\s*=\s*"[^"]*(navbox|editsection|breadcrumb|catlinks|dropdown|screen-reader|sr-only)/i.test(k.raw)) continue;
      if (k.n == "br") t = t.trimEnd() + "\n"; else if (k.n == "hr") t += "\n\n";
      else if (k.n == "pre") t += "\n```\n" + k.text.replace(/^\n/, "").trimEnd() + "\n```\n";
      else if (k.n == "table") { const rows = rowsOf(k, "tr").map(r => r.c.filter(c => /^t[dh]$/.test(c.n)).flatMap(c => [walk(c).trim(), ...Array(Math.max(0, Math.min(64, +c.a.colspan || 1) - 1)).fill("")])); t += "\n\n" + [...k.kids("caption").map(c => walk(c).trim()), grid(rows)].join("\n") + "\n\n"; }
      else if (/^h[1-6]$/.test(k.n)) { const h = walk(k).trim().replace(/\s+/g, " "); if (h) t += "\n\n" + "#".repeat(+k.n[1]) + " " + h + "\n"; }
      else if (/^(ul|ol)$/.test(k.n)) { let i = +(k.a.start ?? 1) || 1; t += "\n" + k.c.map(l => l.n == "li" ? (k.n == "ol" ? `${i++}. ` : "- ") + walk(l, true).trim().replace(/\n+/g, "\n  ") : l.n ? walk({ c: [l] }) : "").filter(x => x.trim()).join("\n") + (list ? "" : "\n\n"); }
      else if (k.n == "ruby") { const r = k.kids("rt").map(x => x.text).join("").trim(), b = k.c.map(x => x.n ? /^(rt|rp)$/.test(x.n) ? "" : walk({ c: [x] }) : x).join("").trim(); t += r ? `${b}（${r}）` : b; }
      else if (k.n == "sup") t += raised(t, walk(k)); else if (/^(del|s|strike)$/.test(k.n)) { const x = walk(k); t += x.trim() ? `~~${x}~~` : x; }
      else if (k.n == "input") { if (/^(checkbox|radio)$/.test(k.a.type)) t += "checked" in k.a ? "☑" : "☐"; }
      else if (k.n == "math") t += k.a.alttext ?? walk(k); else if (k.n == "annotation") continue;
      else if (/^(p|blockquote|dl|figure|section|article|details)$/.test(k.n)) t = t.trimEnd() + "\n\n" + walk(k).trim() + "\n\n"; else if (/^(div|dt|dd|address|form|fieldset|header|footer|main|center|figcaption|summary|tr|li|legend|caption)$/.test(k.n)) t = t.trimEnd() + "\n" + walk(k).trim() + "\n"; else t += walk(k);
    }
    return t;
  };
  const text = walk(main).replace(/ *\n */g, m => m.includes("  ") ? m : "\n").replace(/\n{3,}/g, "\n\n").trim(), name = title && first("title")[0]?.text.replace(/\s+/g, " ").trim();
  return name && !text.slice(0, 400).includes(name) ? name + "\n\n" + text : text;
}
async function epub(z, progress) {
  const root = [...(await z.xml("META-INF/container.xml"))?.all("rootfile") ?? []][0]?.a["full-path"] ?? z.names(/\.opf$/)[0], opf = root && await z.xml(root); if (!opf) fail("壊れています (目次がありません)。");
  if (z.parts.has("META-INF/encryption.xml") && /xmlenc#(aes|kw)/.test(latin(await z.get("META-INF/encryption.xml")))) fail("コピー防止で保護されているため、読めません。");
  const items = {}, out = [], meta = n => [...opf.all(n)].map(e => e.text.trim()).filter(x => x).join("、"); for (const i of opf.all("item")) items[i.a.id] = place(root, decodeURIComponent(i.a.href ?? ""));
  const spine = [...opf.all("itemref")].filter(r => !(items[r.a.idref] ?? "").match(/nav\.xhtml$/)); let size = 0;
  for (const [i, r] of spine.entries()) { progress(i / spine.length); await breathe(); const b = await z.get(items[r.a.idref] ?? ""); if (!b) continue; const t = page(plainText(b), false); if (t) out.push(t); if ((size += t.length) > MAX_TEXT) break; }
  return [meta("title"), meta("creator")].filter(x => x).join("\n") + "\n\n" + out.join("\n\n");
}

// --- RTF
const PAGES = { 128: "shift_jis", 129: "euc-kr", 134: "gb18030", 136: "big5", 161: "windows-1253", 162: "windows-1254", 177: "windows-1255", 178: "windows-1256", 204: "windows-1251", 222: "windows-874", 238: "windows-1250" }, CODES = { 932: "shift_jis", 936: "gb18030", 949: "euc-kr", 950: "big5", 65001: "utf-8", 10001: "shift_jis" };
function rtf(b) {
  const s = latin(b), re = /\\([a-z]{1,32})(-?\d{1,10})? ?|\\'([\da-f]{2})|\\([^a-z])|([{}])|[\r\n]+|([^\\{}\r\n]+)/gi, stack = [], fonts = {}; let out = "", raw = [], base = "windows-1252", g = { skip: false, uc: 1, code: null, font: null, hidden: false }, start = -1, left = 0, m; const notes = [];
  const flush = () => { if (raw.length) { out += decode(Uint8Array.from(raw), g.code ?? base); raw = []; } }, put = t => { if (!g.skip && !g.hidden) { flush(); out += t; } };
  while ((m = re.exec(s))) {
    const [, w, num, hex, sym, brace, text] = m;
    if (brace == "{") { flush(); stack.push(g); g = { ...g, first: true, item: undefined, note: undefined }; if (stack.length > 5000) break; continue; }
    if (brace) {
      flush(); if (g.item != null) out = out.slice(0, g.item) + (/\w/.test(out.slice(g.item)) ? out.slice(g.item).trim() + " " : "- "); if (g.note != null) { notes.push(out.trim().replace(/\s*\n\s*/g, " ")); out = g.note + `[^${notes.length}]`; }
      g = stack.pop() ?? g; continue;
    }
    const first = g.first; g.first = false;
    if (hex) { if (left) left--; else if (g.table == null && !g.skip && !g.hidden) raw.push(parseInt(hex, 16)); continue; }
    if (text) { let t = text; if (left) { const k = Math.min(left, t.length); t = t.slice(k); left -= k; } if (g.skip || g.hidden || g.table != null) continue; if (raw.length) for (const c of t) raw.push(c.charCodeAt(0)); else if (/[\x80-\xff]/.test(t)) for (const c of t) raw.push(c.charCodeAt(0)); else out += t; continue; }
    if (sym) { if (sym == "*") g.skip = g.star = true; else if (sym == "~") put(" "); else if (sym == "_") put("-"); else if (sym == "\n" || sym == "\r") put("\n"); else if (/[\\{}]/.test(sym)) raw.length ? raw.push(sym.charCodeAt(0)) : put(sym); continue; }
    if (!w) continue;
    const n = num == null ? null : +num;
    if (first || g.star && /^(shppict|shpinst|shptxt)$/.test(w)) { if (/^(shptxt|shpinst|shppict)$/.test(w)) g.skip = false; else if (/^(colortbl|stylesheet|info|pict|header[lrf]?|footer[lrf]?|object|objdata|themedata|datastore|xmlnstbl|listtable|listoverridetable|rsidtbl|generator|latentstyles|fldinst|pntext|nonshppict|bkmkstart|bkmkend|sp|annotation|atnid|atnauthor|revtbl|filetbl|private)$/.test(w)) g.skip = true; else if (w == "fonttbl") g.table = true; else if (w == "listtext" && !g.skip) { flush(); g.item = out.length; } }
    if (w == "footnote" && (first || g.star) && !stack.at(-1)?.skip) { flush(); g.skip = false; g.note = out; out = ""; }
    if (g.star) { g.star = false; }
    switch (w) {
      case "ansicpg": base = CODES[n] ?? (n >= 1250 && n <= 1258 ? "windows-" + n : base); break;
      case "f": flush(); if (g.table) g.font = n; else g.code = fonts[n] ?? null; break;
      case "fcharset": if (g.table && g.font != null) fonts[g.font] = PAGES[n] ?? null; break;
      case "uc": g.uc = Math.min(n ?? 1, 8); break;
      case "u": put(String.fromCharCode(n & 65535)); left = g.uc; break;
      case "par": case "line": case "sect": case "page": put("\n"); break;
      case "tab": put("\t"); break; case "cell": case "nestcell": put(" | "); break; case "row": case "nestrow": if (!g.skip) { flush(); const at = Math.min(out.length, Math.max(0, start)); out = out.slice(0, at) + out.slice(at).replace(/\s*\n\s*/g, " ").replace(/[ |]+$/, "") + "\n"; start = -1; } break;
      case "trowd": if (start < 0 && !g.skip) { flush(); start = out.length; } break;
      case "v": flush(); g.hidden = n !== 0; break; case "deleted": g.hidden = true; break; case "plain": flush(); g.hidden = false; break;
      case "emdash": put("—"); break; case "endash": put("–"); break; case "bullet": put("•"); break; case "lquote": put("‘"); break; case "rquote": put("’"); break; case "ldblquote": put("“"); break; case "rdblquote": put("”"); break; case "emspace": case "enspace": put(" "); break;
      case "bin": if (n > 0) re.lastIndex += n; break;
    }
  }
  flush(); for (; g; g = stack.pop()) if (g.note != null) out = g.note + out;  // cut off within a footnote
  return out + notes.map((n, i) => `${i ? "" : "\n\n"}[^${i + 1}]: ${n}`).join("\n");
}

// --- E-mail
const BASE64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const unbase64 = s => { const t = s.replace(/[^A-Za-z0-9+/]/g, ""), out = new Uint8Array(t.length * 3 >> 2); let n = 0, v = 0, k = 0; for (let i = 0; i < t.length; i++) { v = v << 6 | BASE64.indexOf(t[i]); if ((k += 6) >= 8) { k -= 8; out[n++] = v >> k; v &= (1 << k) - 1; } } return out.subarray(0, n); };
const unquote = s => bytes(s.replace(/=[ \t]*\r?\n/g, "").replace(/=([\dA-F]{2})/gi, (_, h) => String.fromCharCode(parseInt(h, 16))));
function mail(b) {
  const words = s => { let r = s.replace(/\?=\s+=\?/g, "?==?"), last = null; r = r.replace(/=\?([^?*]+)(?:\*[^?]*)?\?([bq])\?([^?]*)\?=/gi, (_, c, how, t) => { const d = /b/i.test(how) ? unbase64(t) : unquote(t.replace(/_/g, " ")); return `\x01${c.toLowerCase()}\x02${latin(d)}\x03`; }); while (r != last) { last = r; r = r.replace(/\x01([^\x02]*)\x02([^\x03]*)\x03\x01\1\x02/g, "\x01$1\x02$2"); } return r == s ? plainText(bytes(s)) : r.replace(/\x01([^\x02]*)\x02([^\x03]*)\x03/g, (_, c, t) => decode(bytes(t), c)); };
  const files = [], split = s => { const i = /\r?\n\r?\n/.exec(s), h = {}; for (const l of s.slice(0, i ? i.index : s.length).replace(/\r?\n[ \t]+/g, " ").split(/\r?\n/)) { const k = l.indexOf(":"); if (k > 0) h[l.slice(0, k).toLowerCase()] ??= l.slice(k + 1).trim(); } return [h, i ? s.slice(i.index + i[0].length) : ""]; };
  const param = (h, n) => {  // also in pieces: name*0*=utf-8''%E8...; name*1*=...
    const v = [...(h ?? "").matchAll(new RegExp(`[;\\s]${n}(?:\\*\\d+)?\\*?=(?:"([^"]*)"|([^;\\s]+))`, "gi"))].map(m => m[1] ?? m[2]).join(""), x = /^([\w-]+)'[^']*'(.*)$/.exec(v);
    return x ? plainText(unquote(x[2].replace(/%/g, "=")), x[1]) : v && words(v);
  };
  const part = (s, depth) => {
    const [h, body] = split(s), type = (h["content-type"] ?? "text/plain").toLowerCase(), bound = param(h["content-type"], "boundary"), file = param(h["content-disposition"], "filename") ?? param(h["content-type"], "name");
    if (type.startsWith("multipart/") && bound && depth < 8) {
      const ps = body.split("--" + bound).slice(1).filter(p => !p.startsWith("--")).map(p => p.replace(/^[ \t]*\r?\n/, "")), all = ps.map(p => part(p, depth + 1));
      return type.includes("alternative") ? all.find(t => t?.trim()) ?? "" : all.filter(t => t?.trim()).join("\n\n");
    }
    if (type.startsWith("message/rfc822") && depth < 8) return "--- 転送されたメール ---\n" + message(body, depth + 1);
    if (!type.startsWith("text/") || /^attachment/i.test(h["content-disposition"] ?? "") && !/^text\/plain/.test(type)) { if (file) files.push(file); return ""; }
    const how = (h["content-transfer-encoding"] ?? "").toLowerCase(), d = how.includes("base64") ? unbase64(body) : how.includes("quoted") ? unquote(body) : bytes(body), t = plainText(d, param(h["content-type"], "charset"));
    return (/^attachment/i.test(h["content-disposition"] ?? "") ? `--- ${file || "添付"} ---\n` : "") + (type.startsWith("text/html") ? page(t, false) : t);
  };
  const message = (s, depth) => { const [h] = split(s), t = part(s, depth); return [["subject", "件名"], ["from", "差出人"], ["to", "宛先"], ["cc", "CC"], ["date", "日時"]].filter(([k]) => h[k]).map(([k, n]) => `${n}: ${words(h[k])}`).join("\n") + "\n\n" + t; };
  const t = message(latin(b), 0); return t + (files.length ? `\n\n添付ファイル: ${files.join("、")}` : "");
}

// --- Files from before 2007
function old(b) {
  const has = s => find(b, [...s].join("\0")) >= 0;
  if (has("EncryptedPackage")) fail("パスワードで保護されています。パスワードを外して保存し直すと読めます。");
  const what = has("WordDocument") ? ["Word", ".docx"] : has("Workbook") || has("Book") ? ["Excel", ".xlsx"] : has("PowerPoint Document") ? ["PowerPoint", ".pptx"] : null;
  fail(what ? `古い形式の${what[0]}ファイルです。${what[0]}で${what[1]}として保存し直すと読めます。` : "対応していない形式です。PDFとして保存し直すと読めます。");
}

// --- PDF: the syntax. Names are strings, strings are bytes, commands are Op.
class Ref { constructor(n, g) { this.n = n; this.g = g; } }
class Op { constructor(n) { this.n = n; } }
class Stream { constructor(d, b) { this.d = d; this.b = b; } }
const END = new Op(""), CLOSE = new Op(">>"), SHUT = new Op("]"), OPS = new Map, KIND = new Uint8Array(256);  // 1: space, 2: delimiter
for (const c of "\0\t\n\f\r ") KIND[c.charCodeAt(0)] = 1; for (const c of "()<>[]{}/%") KIND[c.charCodeAt(0)] = 2;
const hexa = c => c > 47 && c < 58 ? c - 48 : (c |= 32) > 96 && c < 103 ? c - 87 : -1;
class Lexer {
  constructor(b, p = 0, refs = false, key = null) { this.b = b; this.p = p; this.refs = refs; this.key = key; }
  space() { const b = this.b; for (;; this.p++) { const c = b[this.p]; if (c == 37) while (this.p < b.length && b[this.p] != 10 && b[this.p] != 13) this.p++; else if (KIND[c] != 1 || c === undefined) return; } }
  next(depth = 0) {
    const b = this.b; this.space(); if (this.p >= b.length) return END;
    const c = b[this.p];
    if (c > 47 && c < 58 || c == 45 || c == 46 || c == 43) {
      const at = this.p, v = this.number();
      if (this.refs && c > 47 && c < 58 && Number.isInteger(v)) { const back = this.p; this.space(); if (this.p > back && b[this.p] > 47 && b[this.p] < 58) { const g = this.number(); this.space(); if (b[this.p] == 82 && (KIND[b[this.p + 1]] || this.p + 1 >= b.length)) { this.p++; return new Ref(v, g); } } this.p = back; }
      if (this.p == at) this.p++; return v;
    }
    if (c == 47) { this.p++; return this.name(); }
    if (c == 40) return this.string();
    if (c == 91) { this.p++; const a = []; if (depth > 99) return a; for (let v; (v = this.next(depth + 1)) != SHUT && v != END;) if (!(v instanceof Op) || !this.refs) a.push(v); else if (v.n == "endobj" || v == CLOSE) { this.p -= v.n.length; break; } return a; }
    if (c == 60) {
      if (b[this.p + 1] == 60) {
        this.p += 2; const d = Object.create(null); if (depth > 99) return d;
        for (let k; (k = this.next(depth + 1)) != CLOSE && k != END;) { if (typeof k != "string") { if (k.n == "endobj" || k.n == "stream") { this.p -= k.n.length; break; } continue; } const v = this.next(depth + 1); if (v == CLOSE || v == END) break; if (!(v instanceof Op)) d[k] ??= v; }
        return d;
      }
      const out = []; let h = -1; for (this.p++; this.p < b.length && b[this.p] != 62; this.p++) { const v = hexa(b[this.p]); if (v < 0) continue; if (h < 0) h = v; else out.push(h << 4 | v), h = -1; } this.p++; if (h >= 0) out.push(h << 4); return this.crypt(Uint8Array.from(out));
    }
    if (c == 93) { this.p++; return SHUT; }
    if (c == 62) { this.p += b[this.p + 1] == 62 ? 2 : 1; return b[this.p - 2] == 62 ? CLOSE : this.next(depth); }
    if (c == 41) { this.p++; return this.next(depth); }
    if (c == 123 || c == 125) { this.p++; return new Op(String.fromCharCode(c)); }
    let e = this.p; while (e < b.length && !KIND[b[e]] && e - this.p < 40) e++; let w = ""; for (let i = this.p; i < e; i++) w += String.fromCharCode(b[i]); this.p = e;
    if (w == "true") return true; if (w == "false") return false; if (w == "null") return null;
    let o = OPS.get(w); if (!o) { o = new Op(w); if (OPS.size < 5000) OPS.set(w, o); } return o;
  }
  number() {
    const b = this.b; let c = b[this.p], neg = false, v = 0, d = 0; while (c == 45 || c == 43) neg ||= c == 45, c = b[++this.p];
    for (; c > 47 && c < 58; c = b[++this.p]) v = v * 10 + c - 48; if (c == 46) for (c = b[++this.p], d = 1; c > 47 && c < 58; c = b[++this.p]) v = v * 10 + c - 48, d *= 10;
    if (c == 45) while (c == 45 || c > 47 && c < 58) c = b[++this.p];
    if (d) v /= d; return neg ? -v : v;
  }
  name() { const b = this.b; let s = ""; for (; this.p < b.length && !KIND[b[this.p]]; this.p++) { let c = b[this.p]; if (c == 35) { const h = hexa(b[this.p + 1]), l = hexa(b[this.p + 2]); if (h >= 0 && l >= 0) c = h << 4 | l, this.p += 2; } s += String.fromCharCode(c); } return s; }
  string() {
    const b = this.b, out = []; let deep = 0;
    for (this.p++; this.p < b.length; this.p++) {
      let c = b[this.p]; if (c == 41 && !deep--) { this.p++; break; } if (c == 40) deep++;
      if (c == 92) { c = b[++this.p]; if (c > 47 && c < 56) { let v = c - 48; for (let i = 0; i < 2 && b[this.p + 1] > 47 && b[this.p + 1] < 56; i++) v = v * 8 + b[++this.p] - 48; c = v & 255; } else if (c == 13) { if (b[this.p + 1] == 10) this.p++; continue; } else if (c == 10) continue; else c = { 110: 10, 114: 13, 116: 9, 98: 8, 102: 12 }[c] ?? c; }
      out.push(c);
    }
    return this.crypt(Uint8Array.from(out));
  }
  crypt(s) { return this.key ? this.key(s) : s; }
}

// --- PDF: the file. The table of objects may be a table, a stream or wrong; then the objects are looked for.
const isDict = x => x !== null && typeof x == "object" && !Array.isArray(x) && !(x instanceof Uint8Array) && !(x instanceof Ref) && !(x instanceof Stream) && !(x instanceof Op);
class Pdf {
  constructor(b) {
    this.b = b; this.where = new Map; this.got = new Map; this.busy = new Set; this.packs = new Map; this.left = 1024 * MB; this.base = Math.max(0, find(b, "%PDF-", 0, 2048)); this.trailer = Object.create(null);
    try { this.tables(); } catch {}
    if (!this.trailer.Root) this.search();
    this.protect(); if (!this.root()) this.search();
  }
  root() { const r = this.get(this.trailer.Root); return isDict(r) && isDict(this.get(r.Pages)) ? r : null; }
  tables() {
    let i = this.b.length; do i = this.b.lastIndexOf(115, i - 1); while (i >= 0 && !(find(this.b, "startxref", i, i + 9) == i) && i > this.b.length - 4096); if (i < 0) return;
    const l = new Lexer(this.b, i); l.next(); const todo = [l.next()], seen = new Set;
    while (todo.length && seen.size < 4096) {
      let at = todo.shift(); if (typeof at != "number" || seen.has(at)) continue; seen.add(at); let x = new Lexer(this.b, at, true), w = x.next();
      if (this.base && !(w.n == "xref" || typeof w == "number" && find(this.b, "obj", x.p, x.p + 20) >= 0)) x = new Lexer(this.b, at + this.base, true), w = x.next();
      let d; if (w.n == "xref") {
        for (;;) {
          const a = x.next(); if (a?.n == "trailer") break; if (typeof a != "number") return; let n = x.next(); x.refs = false;
          for (let k = a; n-- > 0; k++) { const o = x.next(), g = x.next(), t = x.next(); if (t?.n == "n") { if (o && !this.where.has(k)) this.where.set(k, { at: o, g }); } else if (t?.n == "f") { if (!this.where.has(k)) this.where.set(k, null); } else { x.p -= 7; break; } } x.refs = true;
        }
        d = x.next(); if (!isDict(d)) return; if (d.XRefStm) todo.unshift(d.XRefStm);
      } else {
        const s = this.object(at + (this.base && find(this.b, "obj", at, at + 30) < 0 ? this.base : 0), null); if (!(s instanceof Stream)) return; d = s.d;
        const t = this.data(s), W = d.W, I = d.Index ?? [0, d.Size]; let p = 0; if (!(W?.length > 2 && W.every(w => w >= 0 && w < 9) && W[0] + W[1] + W[2])) return; const num = n => { let v = 0; while (n--) v = v * 256 + t[p++]; return v; };
        for (let i = 0; i + 1 < I.length; i += 2) for (let k = I[i], e = k + I[i + 1]; k < e && p < t.length; k++) { const y = W[0] ? num(W[0]) : 1, a = num(W[1]), c = num(W[2]); if (!this.where.has(k)) this.where.set(k, y == 1 ? { at: a, g: c } : y == 2 ? { pack: a, i: c } : null); }
      }
      for (const k in d) this.trailer[k] ??= d[k]; if (d.Prev != null) todo.push(this.get(d.Prev));
    }
  }
  search() {
    if (this.searched) return; this.searched = true; const b = this.b, found = new Map, packs = []; this.got.clear(); this.packs.clear();
    for (let i = find(b, "obj"); i >= 0; i = find(b, "obj", i + 3)) {
      let p = i - 1; const back = () => { while (p >= 0 && KIND[b[p]] == 1) p--; const e = p; while (p >= 0 && b[p] > 47 && b[p] < 58) p--; return e > p ? +latin(b.subarray(p + 1, e + 1)) : -1; };
      const g = back(), n = g >= 0 ? back() : -1; if (n < 0 || n > 1e8) continue; found.set(n, { at: p + 1, g }); const h = latin(b.subarray(i + 3, i + 300)); if (/\/ObjStm\b/.test(h)) packs.push(n);
    }
    this.where = found; const trailers = [];
    for (let i = find(b, "trailer"); i >= 0; i = find(b, "trailer", i + 7)) { const d = new Lexer(b, i + 7, true).next(); if (isDict(d)) trailers.push(d); }
    for (const [, e] of found) { const h = latin(b.subarray(e.at, e.at + 400)); if (/\/XRef\b/.test(h)) { const s = this.object(e.at, null); if (s?.d?.Root) trailers.push(s.d); } else if (/\/Catalog\b/.test(h) && !trailers.some(t => t.Root)) { const d = this.object(e.at, null); if (d?.Type == "Catalog") this.lost = new Ref(+/^\s*(\d+)/.exec(h)?.[1], e.g); } }
    const t = Object.create(null); for (const d of trailers.reverse()) for (const k in d) t[k] ??= d[k]; if (!isDict(this.fetch(t.Root?.n))) t.Root = this.lost; this.trailer = t;
    if (this.trailer.Encrypt && !this.key) this.protect();
    for (const n of packs) { const s = this.pack(n); s?.ids.forEach((k, i) => { if (!found.has(k)) found.set(k, { pack: n, i }); }); }
    if (!this.root()) for (const [n] of found) { const o = this.fetch(n); if (o?.Type == "Catalog") { t.Root = new Ref(n, 0); break; } }
  }
  get(x) { for (let i = 0; x instanceof Ref && i < 32; i++) x = this.fetch(x.n); return x instanceof Ref ? null : x ?? null; }
  fetch(n) {
    if (this.got.has(n)) return this.got.get(n);
    const e = this.where.get(n); if (!e || this.busy.has(n)) return null; this.busy.add(n); let v = null;
    try {
      if (e.at != null) { v = this.object(e.at, n); if (v === undefined && this.base) v = this.object(e.at + this.base, n); if (v === undefined && !this.searched) { this.busy.delete(n); this.search(); return this.fetch(n); } }
      else { const s = this.pack(e.pack); const i = s ? s.ids[e.i] == n ? e.i : s.ids.indexOf(n) : -1; v = i >= 0 ? s.at(i) : null; }
    } finally { this.busy.delete(n); }
    this.got.set(n, v ?? null); return v ?? null;
  }
  pack(n) {
    if (this.packs.has(n)) return this.packs.get(n); this.packs.set(n, null);
    const s = this.fetch(n); if (!(s instanceof Stream)) return null; const b = this.data(s), l = new Lexer(b), ids = [], off = [], count = Math.min(this.get(s.d.N) ?? 0, 1e6), first = this.get(s.d.First) ?? 0;
    for (let i = 0; i < count; i++) { const a = l.next(), o = l.next(); if (typeof a != "number" || typeof o != "number") break; ids.push(a); off.push(o); }
    const p = { ids, at: i => { const v = new Lexer(b, first + off[i], true).next(); return v instanceof Op ? null : v; } }; this.packs.set(n, p); return p;
  }
  // What stands at a place of the file; undefined when it is not object n
  object(at, n) {
    const b = this.b, l = new Lexer(b, at, true), a = l.next(), g = l.next(), o = l.next(); if (o?.n?.slice(0, 3) != "obj" || n != null && a !== n) return undefined; if (o.n.length > 3) l.p -= o.n.length - 3;
    const secret = this.key && n != null ? this.key(n, g) : null; l.key = secret?.text; const v = l.next(); if (v instanceof Op) return null; if (!isDict(v)) return v;
    l.space(); if (find(b, "stream", l.p, l.p + 6) != l.p) return v;
    let s = l.p + 6; if (b[s] == 32) while (b[s] == 32) s++; if (b[s] == 13) s++; if (b[s] == 10) s++;
    let len = this.get(v.Length); const e = new Lexer(b, s + len); if (typeof len == "number" && len >= 0 && s + len <= b.length) { e.space(); if (find(b, "endstream", e.p, e.p + 9) != e.p) len = null; } else len = null;
    if (len == null) { let z = find(b, "endstream", s); if (z < 0) z = find(b, "endobj", s); if (z < 0) z = b.length; if (b[z - 1] == 10) z--; if (b[z - 1] == 13) z--; len = Math.max(0, z - s); }
    const r = new Stream(v, b.subarray(s, s + len)); r.key = v.Type == "XRef" ? null : secret?.data; return r;
  }
  data(s, max = MAX_XML) {
    if (!(s instanceof Stream)) return new Uint8Array(0); max = Math.min(max, this.left);
    let b = s.key ? s.key(s.b) : s.b; const f = [].concat(this.get(s.d.Filter ?? s.d.F) ?? []), ps = [].concat(this.get(s.d.DecodeParms ?? s.d.DP) ?? []);
    for (let i = 0; i < f.length && i < 8; i++) {
      const p = this.get(ps[i]) ?? {}, n = this.get(f[i]);
      if (n == "FlateDecode" || n == "Fl") b = predict(inflate(b, max), p, this); else if (n == "LZWDecode" || n == "LZW") b = predict(lzw(b, this.get(p.EarlyChange) ?? 1, max), p, this);
      else if (n == "ASCII85Decode" || n == "A85") b = ascii85(b, max); else if (n == "ASCIIHexDecode" || n == "AHx") b = hexed(b); else if (n == "RunLengthDecode" || n == "RL") b = runs(b, max); else if (n == "Crypt") continue; else return new Uint8Array(0);  // a picture
    }
    this.left -= b.length; return b;
  }
  // Files that anybody may open are encrypted too, with an empty password.
  protect() {
    const e = this.get(this.trailer.Encrypt); if (!isDict(e) || this.key) return; const G = k => this.get(e[k]), V = G("V") ?? 0, R = G("R") ?? 2, O = G("O"), U = G("U"), id = this.get(this.get(this.trailer.ID)?.[0]) ?? new Uint8Array(0), empty = new Uint8Array(0), same = (a, b, n) => { for (let i = 0; i < n; i++) if (a[i] != b[i]) return false; return true; };
    if (e.Filter && this.get(e.Filter) != "Standard" || !(O instanceof Uint8Array) || !(U instanceof Uint8Array)) throw new Unreadable("locked"); let key, ok;
    if (R >= 5) {
      const h = (salt, extra) => R == 5 ? sha2(256, join(salt, extra)) : hash6(salt, extra);
      ok = same(h(U.subarray(32, 40), empty), U, 32); if (ok) key = aes(h(U.subarray(40, 48), empty), G("UE"), new Uint8Array(16), false);
      else if (same(h(O.subarray(32, 40), U.subarray(0, 48)), O, 32)) ok = true, key = aes(h(O.subarray(40, 48), U.subarray(0, 48)), G("OE"), new Uint8Array(16), false);
    } else {
      const PAD = bytes("\x28\xBF\x4E\x5E\x4E\x75\x8A\x41\x64\x00\x4E\x56\xFF\xFA\x01\x08\x2E\x2E\x00\xB6\xD0\x68\x3E\x80\x2F\x0C\xA9\xFE\x64\x53\x69\x7A"), P = G("P") | 0, cf = this.get(this.get(e.CF)?.[G("StmF")]);
      let n = V == 1 ? 5 : (G("Length") ?? this.get(cf?.Length) ?? 40); if (n > 32) n >>= 3; if (V == 4) n = 16; n = Math.min(16, Math.max(5, n));
      const make = pw => { let k = md5(join(pw, O.subarray(0, 32), Uint8Array.of(P, P >> 8, P >> 16, P >> 24), id, R >= 4 && G("EncryptMetadata") === false ? Uint8Array.of(255, 255, 255, 255) : empty)); if (R >= 3) for (let i = 0; i < 50; i++) k = md5(k.subarray(0, n)); return k.subarray(0, n); };
      const good = k => { if (R < 3) return same(rc4(k, PAD), U, 32); let x = rc4(k, md5(join(PAD, id))); for (let i = 1; i < 20; i++) x = rc4(k.map(c => c ^ i), x); return same(x, U, 16); };
      key = make(PAD); ok = good(key); if (!ok) { let k = md5(PAD); if (R >= 3) for (let i = 0; i < 50; i++) k = md5(k); k = k.subarray(0, n); let x = O.subarray(0, 32); for (let i = R >= 3 ? 19 : 0; i >= 0; i--) x = rc4(k.map(c => c ^ i), x); key = make(x); ok = good(key); }
    }
    if (!ok) throw new Unreadable("locked");
    const how = n => { if (V < 4) return "V2"; const f = G(n); return f == "Identity" || !f ? null : this.get(this.get(this.get(e.CF)?.[f])?.CFM) ?? "V2"; }, stm = how("StmF"), str = how("StrF");
    const use = (cfm, n, g) => { if (!cfm || cfm == "None") return null; if (cfm == "AESV3") return s => unpad(aes(key, s.subarray(16), s, false)); const k = md5(join(key, Uint8Array.of(n, n >> 8, n >> 16, g, g >> 8), cfm == "AESV2" ? bytes("sAlT") : empty)).subarray(0, Math.min(16, key.length + 5)); return cfm == "AESV2" ? s => unpad(aes(k, s.subarray(16), s, false)) : s => rc4(k, s); };
    this.got.clear(); this.packs.clear(); const own = this.trailer.Encrypt instanceof Ref ? this.trailer.Encrypt.n : -1; this.key = (n, g) => n == own ? null : { text: use(str, n, g), data: use(stm, n, g) };
  }
  pages() {
    const out = [], seen = new Set, walk = (ref, up, depth) => {
      if (ref instanceof Ref) { if (seen.has(ref.n)) return; seen.add(ref.n); } const d = this.get(ref); if (!isDict(d) || depth > 200 || out.length > 1e5) return; const p = Object.create(null); for (const k of ["Resources", "MediaBox", "CropBox", "Rotate"]) p[k] = d[k] ?? up[k];
      const kids = this.get(d.Kids); if (Array.isArray(kids) && d.Type != "Page") for (const k of kids) walk(k, p, depth + 1); else out.push(Object.assign(p, { Contents: d.Contents, Annots: d.Annots }));
    };
    walk(this.root()?.Pages, {}, 0);
    if (!out.length) { this.search(); walk(this.root()?.Pages, {}, 0); }
    if (!out.length) for (const n of [...this.where.keys()].sort((a, b) => a - b)) if (this.fetch(n)?.Type == "Page") walk(new Ref(n, 0), {}, 0);
    return out;
  }
}
const join = (...a) => { const out = new Uint8Array(a.reduce((n, x) => n + x.length, 0)); let p = 0; for (const x of a) out.set(x, p), p += x.length; return out; };
const unpad = b => { const n = b[b.length - 1]; return n > 0 && n < 17 ? b.subarray(0, b.length - n) : b; };
const hexed = b => { const out = new Uint8Array(b.length + 1 >> 1); let n = 0, h = -1; for (const c of b) { if (c == 62) break; const v = hexa(c); if (v < 0) continue; if (h < 0) h = v; else out[n++] = h << 4 | v, h = -1; } if (h >= 0) out[n++] = h << 4; return out.subarray(0, n); };
const ascii85 = (b, max) => { const out = new Uint8Array(Math.min(max, b.length * 4) + 4); let n = 0, v = 0, k = 0; for (let i = b[0] == 60 && b[1] == 126 ? 2 : 0; i < b.length && n < max; i++) { const c = b[i]; if (c == 126) break; if (c == 122 && !k) { n += 4; continue; } if (c < 33 || c > 117) continue; v = v * 85 + c - 33; if (++k == 5) { out[n++] = v >>> 24; out[n++] = v >>> 16; out[n++] = v >>> 8; out[n++] = v; v = k = 0; } } if (k > 1) { for (let i = k; i < 5; i++) v = v * 85 + 84; for (let i = 1; i < k; i++) out[n++] = Math.floor(v / 2 ** (32 - 8 * i)); } return out.subarray(0, n); };
const runs = (b, max) => {
  let out = null; for (;;) { let n = 0; for (let i = 0; i < b.length && n < max;) { const c = b[i++]; if (c == 128) break; const k = Math.min(max - n, c < 128 ? Math.min(c + 1, b.length - i) : 257 - c); if (c < 128) out?.set(b.subarray(i, i + k), n), i += c + 1; else out?.fill(b[i], n, n + k), i++; n += k; } if (out) return out; out = new Uint8Array(n); }
};
function lzw(b, early, max) {
  let out = new Uint8Array(Math.min(max, b.length * 6 + 1024)), n = 0, size = 9, next = 258, hold = 0, have = 0, old = -1; const from = new Uint32Array(4097), len = new Uint16Array(4097);
  for (let i = 0; i <= b.length;) {
    while (have < size) hold = hold << 8 | b[i++], have += 8; const c = hold >> have - size & (1 << size) - 1; have -= size; hold &= (1 << have) - 1;
    if (c == 257) break; if (c == 256) { size = 9; next = 258; old = -1; continue; }
    const at = n, l = c < 256 ? 1 : c < next ? len[c] : old >= 0 ? len[4096] + 1 : 0; if (!l) break; if (n + l > out.length) { if (n + l > max) break; const o = new Uint8Array(Math.min(max, Math.max(n + l, out.length * 2))); o.set(out); out = o; }
    if (c < 256) out[n++] = c; else { const s = c < next ? from[c] : from[4096]; for (let k = 0; k < l; k++) out[n++] = out[s + k]; }
    if (old >= 0 && next < 4096) { from[next] = from[4096]; len[next++] = len[4096] + 1; } from[4096] = at; len[4096] = l; old = c; size = next + early > 2047 ? 12 : next + early > 1023 ? 11 : next + early > 511 ? 10 : 9;
  }
  return out.subarray(0, n);
}
function predict(b, p, pdf) {
  const k = pdf.get(p.Predictor) ?? 1; if (k < 2) return b; const colors = pdf.get(p.Colors) ?? 1, bits = pdf.get(p.BitsPerComponent) ?? 8, w = Math.min(1e7, Math.max(1, (pdf.get(p.Columns) ?? 1) * colors * bits + 7 >> 3)), z = Math.max(1, colors * bits + 7 >> 3);
  if (k == 2) { if (bits == 8) for (let r = 0; r < b.length; r += w) for (let i = r + z; i < r + w && i < b.length; i++) b[i] += b[i - z]; return b; }
  const rows = Math.ceil(b.length / (w + 1)), out = new Uint8Array(rows * w);
  for (let r = 0, i = 0, o = 0; r < rows; r++, o += w) {
    const t = b[i++]; for (let j = 0; j < w && i < b.length; j++, i++) { const a = j < z ? 0 : out[o + j - z], u = r ? out[o + j - w] : 0; let v = b[i]; if (t == 1) v += a; else if (t == 2) v += u; else if (t == 3) v += a + u >> 1; else if (t == 4) { const c = j < z || !r ? 0 : out[o + j - w - z], q = a + u - c, x = Math.abs(q - a), y = Math.abs(q - u), d = Math.abs(q - c); v += x <= y && x <= d ? a : y <= d ? u : c; } out[o + j] = v; }
  }
  return out;
}

// --- PDF: the ciphers it may use. The page has no crypto.subtle on a plain http address, and that has neither MD5 nor RC4.
const rc4 = (key, b) => { const s = Uint8Array.from({ length: 256 }, (_, i) => i), out = new Uint8Array(b.length); for (let i = 0, j = 0; i < 256; i++) { j = j + s[i] + key[i % key.length] & 255; [s[i], s[j]] = [s[j], s[i]]; } for (let k = 0, i = 0, j = 0; k < b.length; k++) { i = i + 1 & 255; const a = s[i]; j = j + a & 255; const c = s[j]; s[i] = c; s[j] = a; out[k] = b[k] ^ s[a + c & 255]; } return out; };
const SINES = Int32Array.from({ length: 64 }, (_, i) => Math.floor(Math.abs(Math.sin(i + 1)) * 2 ** 32)), TURNS = [[7, 12, 17, 22], [5, 9, 14, 20], [4, 11, 16, 23], [6, 10, 15, 21]];
function md5(b) {
  const n = (b.length + 72 >> 6) << 6, m = new Uint8Array(n), v = new DataView(m.buffer); m.set(b); m[b.length] = 128; v.setUint32(n - 8, b.length << 3, true); let h = [0x67452301, 0xefcdab89 | 0, 0x98badcfe | 0, 0x10325476];
  for (let p = 0; p < n; p += 64) { let [a, c, d, e] = h; for (let i = 0; i < 64; i++) { const r = i >> 4, f = r == 0 ? c & d | ~c & e : r == 1 ? e & c | ~e & d : r == 2 ? c ^ d ^ e : d ^ (c | ~e), g = r == 0 ? i : r == 1 ? 5 * i + 1 & 15 : r == 2 ? 3 * i + 5 & 15 : 7 * i & 15, x = a + f + SINES[i] + v.getInt32(p + g * 4, true) | 0, s = TURNS[r][i & 3]; a = e; e = d; d = c; c = c + (x << s | x >>> 32 - s) | 0; } h = [h[0] + a | 0, h[1] + c | 0, h[2] + d | 0, h[3] + e | 0]; }
  const out = new Uint8Array(16), o = new DataView(out.buffer); h.forEach((x, i) => o.setInt32(i * 4, x, true)); return out;
}
let K2, H2; const M64 = (1n << 64n) - 1n;
function sha2(bits, b) {
  if (!K2) { const primes = []; for (let i = 2; primes.length < 80; i++) if (primes.every(p => i % p)) primes.push(i); const root = (n, k) => { let lo = 0n, hi = 1n << 76n; while (lo < hi) { const m = lo + hi + 1n >> 1n; if (m ** k <= n) lo = m; else hi = m - 1n; } return lo & M64; }; K2 = primes.map(p => root(BigInt(p) << 192n, 3n)); H2 = primes.slice(0, 16).map(p => root(BigInt(p) << 128n, 2n)); }
  const small = bits == 256, W = small ? 32n : 64n, mask = (1n << W) - 1n, B = small ? 64 : 128, z = B / 16, rounds = small ? 64 : 80, n = Math.ceil((b.length + 1 + z * 2) / B) * B, m = new Uint8Array(n), v = new DataView(m.buffer); m.set(b); m[b.length] = 128; v.setUint32(n - 4, b.length * 8);
  const r = (x, k) => (x >> k | x << W - k) & mask, S = small ? [2n, 13n, 22n, 6n, 11n, 25n, 7n, 18n, 3n, 17n, 19n, 10n] : [28n, 34n, 39n, 14n, 18n, 41n, 1n, 8n, 7n, 19n, 61n, 6n], cut = x => small ? x >> 32n : x; let h = (bits == 384 ? H2.slice(8) : H2.slice(0, 8)).map(cut); const w = [];
  for (let p = 0; p < n; p += B) {
    for (let i = 0; i < rounds; i++) w[i] = i < 16 ? small ? BigInt(v.getUint32(p + i * 4)) : v.getBigUint64(p + i * 8) : w[i - 16] + (r(w[i - 15], S[6]) ^ r(w[i - 15], S[7]) ^ w[i - 15] >> S[8]) + w[i - 7] + (r(w[i - 2], S[9]) ^ r(w[i - 2], S[10]) ^ w[i - 2] >> S[11]) & mask;
    let [a, c, d, e, f, g, x, y] = h; for (let i = 0; i < rounds; i++) { const t = y + (r(f, S[3]) ^ r(f, S[4]) ^ r(f, S[5])) + (f & g ^ ~f & mask & x) + cut(K2[i]) + w[i], u = (r(a, S[0]) ^ r(a, S[1]) ^ r(a, S[2])) + (a & c ^ a & d ^ c & d); y = x; x = g; g = f; f = e + t & mask; e = d; d = c; c = a; a = t + u & mask; } h = [a, c, d, e, f, g, x, y].map((q, i) => q + h[i] & mask);
  }
  const out = new Uint8Array(8 * z), o = new DataView(out.buffer); h.forEach((x, i) => small ? o.setUint32(i * 4, Number(x)) : o.setBigUint64(i * 8, x)); return out.subarray(0, bits / 8);
}
const hash6 = (salt, extra) => { let k = sha2(256, join(salt, extra)); for (let i = 0, last = 0; i < 64 || last > i - 32; i++) { const one = join(k, extra), all = new Uint8Array(one.length * 64); for (let j = 0; j < 64; j++) all.set(one, j * one.length); const e = aes(k.subarray(0, 16), all, k.subarray(16, 32), true); last = e[e.length - 1]; k = sha2([256, 384, 512][e.subarray(0, 16).reduce((a, x) => a + x, 0) % 3], e); } return k.subarray(0, 32); };
let BOX, UNBOX, UNMIX, BACKWARD;
function aes(key, b, iv, forth) {
  const twice = x => x << 1 ^ (x > 127 ? 0x11b : 0);
  if (!BOX) { BOX = new Uint8Array(256); UNBOX = new Uint8Array(256); let p = 1, q = 1; do { p = p ^ twice(p); q ^= q << 1; q ^= q << 2; q ^= q << 4; q &= 255; if (q & 128) q ^= 9; const x = q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4); BOX[p] = x & 255 ^ 99; } while (p != 1); BOX[0] = 99; BOX.forEach((x, i) => UNBOX[x] = i); UNMIX = [0, 1, 2, 3].map(() => new Uint32Array(256)); for (let i = 0; i < 256; i++) { const a = twice(i), c = twice(a), d = twice(c); let w = (d ^ c ^ a) << 24 | (d ^ i) << 16 | (d ^ c ^ i) << 8 | (d ^ a ^ i); for (let k = 0; k < 4; k++) { UNMIX[k][i] = w; w = w >>> 8 | w << 24; } } BACKWARD = UNMIX.map(t => t.map((_, i) => t[UNBOX[i]])); }
  const nk = key.length >> 2, rounds = nk + 6, w = new Uint8Array(16 * (rounds + 1)); w.set(key);
  for (let i = nk, rc = 1; i < 4 * (rounds + 1); i++) { let t = [...w.subarray(i * 4 - 4, i * 4)]; if (i % nk == 0) { t = [BOX[t[1]] ^ rc, BOX[t[2]], BOX[t[3]], BOX[t[0]]]; rc = twice(rc) & 255; } else if (nk > 6 && i % nk == 4) t = t.map(x => BOX[x]); for (let k = 0; k < 4; k++) w[i * 4 + k] = w[(i - nk) * 4 + k] ^ t[k]; }
  const out = new Uint8Array(b.length & ~15); let s = new Uint8Array(16), prev = iv.subarray(0, 16);
  if (forth) { for (let p = 0; p < out.length; p += 16) { for (let i = 0; i < 16; i++) s[i] = b[p + i] ^ prev[i] ^ w[i]; for (let r = 1; r <= rounds; r++) { const t = new Uint8Array(16); for (let i = 0; i < 16; i++) t[i] = BOX[s[i + (i & 3) * 4 & 15]]; if (r < rounds) for (let c = 0; c < 16; c += 4) { const [a, d, e, f] = t.subarray(c, c + 4), x = a ^ d ^ e ^ f; t[c] ^= x ^ twice(a ^ d); t[c + 1] ^= x ^ twice(d ^ e); t[c + 2] ^= x ^ twice(e ^ f); t[c + 3] ^= x ^ twice(f ^ a); } for (let i = 0; i < 16; i++) s[i] = t[i] ^ w[r * 16 + i]; } out.set(s, p); prev = out.subarray(p, p + 16); } return out; }
  const rk = Uint32Array.from({ length: 4 * (rounds + 1) }, (_, i) => { const v = w[i * 4] << 24 | w[i * 4 + 1] << 16 | w[i * 4 + 2] << 8 | w[i * 4 + 3]; return i < 4 || i >= 4 * rounds ? v : UNMIX[0][v >>> 24] ^ UNMIX[1][v >>> 16 & 255] ^ UNMIX[2][v >>> 8 & 255] ^ UNMIX[3][v & 255]; });
  const [A, B, C, D] = BACKWARD, V = new DataView(b.buffer, b.byteOffset, b.length), O = new DataView(out.buffer), P = new DataView(iv.buffer, iv.byteOffset, 16); let x0 = P.getInt32(0), x1 = P.getInt32(4), x2 = P.getInt32(8), x3 = P.getInt32(12); const end = 4 * rounds, last = (a, c, d, e, k) => (UNBOX[a >>> 24] << 24 | UNBOX[c >>> 16 & 255] << 16 | UNBOX[d >>> 8 & 255] << 8 | UNBOX[e & 255]) ^ rk[k];
  for (let p = 0; p < out.length; p += 16) {
    const c0 = V.getInt32(p), c1 = V.getInt32(p + 4), c2 = V.getInt32(p + 8), c3 = V.getInt32(p + 12); let a = c0 ^ rk[end], c = c1 ^ rk[end + 1], d = c2 ^ rk[end + 2], e = c3 ^ rk[end + 3];
    for (let k = end - 4; k > 0; k -= 4) { const q = A[a >>> 24] ^ B[e >>> 16 & 255] ^ C[d >>> 8 & 255] ^ D[c & 255] ^ rk[k], r = A[c >>> 24] ^ B[a >>> 16 & 255] ^ C[e >>> 8 & 255] ^ D[d & 255] ^ rk[k + 1], t = A[d >>> 24] ^ B[c >>> 16 & 255] ^ C[a >>> 8 & 255] ^ D[e & 255] ^ rk[k + 2]; e = A[e >>> 24] ^ B[d >>> 16 & 255] ^ C[c >>> 8 & 255] ^ D[a & 255] ^ rk[k + 3]; a = q; c = r; d = t; }
    O.setInt32(p, last(a, e, d, c, 0) ^ x0); O.setInt32(p + 4, last(c, a, e, d, 1) ^ x1); O.setInt32(p + 8, last(d, c, a, e, 2) ^ x2); O.setInt32(p + 12, last(e, d, c, a, 3) ^ x3); x0 = c0; x1 = c1; x2 = c2; x3 = c3;
  }
  return out;
}

// --- PDF: from codes to characters
const NAMES = {}, STD = ".notdef space exclam quotedbl numbersign dollar percent ampersand quoteright parenleft parenright asterisk plus comma hyphen period slash zero one two three four five six seven eight nine colon semicolon less equal greater question at A B C D E F G H I J K L M N O P Q R S T U V W X Y Z bracketleft backslash bracketright asciicircum underscore quoteleft a b c d e f g h i j k l m n o p q r s t u v w x y z braceleft bar braceright asciitilde exclamdown cent sterling fraction yen florin section currency quotesingle quotedblleft guillemotleft guilsinglleft guilsinglright fi fl endash dagger daggerdbl periodcentered paragraph bullet quotesinglbase quotedblbase quotedblright guillemotright ellipsis perthousand questiondown grave acute circumflex tilde macron breve dotaccent dieresis ring cedilla hungarumlaut ogonek caron emdash AE ordfeminine Lslash Oslash OE ordmasculine ae dotlessi lslash oslash oe germandbls onesuperior logicalnot mu trademark Eth onehalf plusminus Thorn onequarter divide brokenbar degree thorn threequarters twosuperior registered minus eth multiply threesuperior copyright Aacute Acircumflex Adieresis Agrave Aring Atilde Ccedilla Eacute Ecircumflex Edieresis Egrave Iacute Icircumflex Idieresis Igrave Ntilde Oacute Ocircumflex Odieresis Ograve Otilde Scaron Uacute Ucircumflex Udieresis Ugrave Yacute Ydieresis Zcaron aacute acircumflex adieresis agrave aring atilde ccedilla eacute ecircumflex edieresis egrave iacute icircumflex idieresis igrave ntilde oacute ocircumflex odieresis ograve otilde scaron uacute ucircumflex udieresis ugrave yacute ydieresis zcaron exclamsmall Hungarumlautsmall dollaroldstyle dollarsuperior ampersandsmall Acutesmall parenleftsuperior parenrightsuperior twodotenleader onedotenleader zerooldstyle oneoldstyle twooldstyle threeoldstyle fouroldstyle fiveoldstyle sixoldstyle sevenoldstyle eightoldstyle nineoldstyle commasuperior threequartersemdash periodsuperior questionsmall asuperior bsuperior centsuperior dsuperior esuperior isuperior lsuperior msuperior nsuperior osuperior rsuperior ssuperior tsuperior ff ffi ffl parenleftinferior parenrightinferior Circumflexsmall hyphensuperior Gravesmall Asmall Bsmall Csmall Dsmall Esmall Fsmall Gsmall Hsmall Ismall Jsmall Ksmall Lsmall Msmall Nsmall Osmall Psmall Qsmall Rsmall Ssmall Tsmall Usmall Vsmall Wsmall Xsmall Ysmall Zsmall colonmonetary onefitted rupiah Tildesmall exclamdownsmall centoldstyle Lslashsmall Scaronsmall Zcaronsmall Dieresissmall Brevesmall Caronsmall Dotaccentsmall Macronsmall figuredash hypheninferior Ogoneksmall Ringsmall Cedillasmall questiondownsmall oneeighth threeeighths fiveeighths seveneighths onethird twothirds zerosuperior foursuperior fivesuperior sixsuperior sevensuperior eightsuperior ninesuperior zeroinferior oneinferior twoinferior threeinferior fourinferior fiveinferior sixinferior seveninferior eightinferior nineinferior centinferior dollarinferior periodinferior commainferior Agravesmall Aacutesmall Acircumflexsmall Atildesmall Adieresissmall Aringsmall AEsmall Ccedillasmall Egravesmall Eacutesmall Ecircumflexsmall Edieresissmall Igravesmall Iacutesmall Icircumflexsmall Idieresissmall Ethsmall Ntildesmall Ogravesmall Oacutesmall Ocircumflexsmall Otildesmall Odieresissmall OEsmall Oslashsmall Ugravesmall Uacutesmall Ucircumflexsmall Udieresissmall Yacutesmall Thornsmall Ydieresissmall 001.000 001.001 001.002 001.003 Black Bold Book Light Medium Regular Roman Semibold".split(" ");
"exclam ! quotedbl \" numbersign # dollar $ percent % ampersand & quoteright ’ parenleft ( parenright ) asterisk * plus + comma , hyphen - period . slash / zero 0 one 1 two 2 three 3 four 4 five 5 six 6 seven 7 eight 8 nine 9 colon : semicolon ; less < equal = greater > question ? at @ bracketleft [ backslash \\ bracketright ] asciicircum ^ underscore _ quoteleft ‘ braceleft { bar | braceright } asciitilde ~ exclamdown ¡ cent ¢ sterling £ fraction ⁄ yen ¥ florin ƒ section § currency ¤ quotesingle ' quotedblleft “ guillemotleft « guilsinglleft ‹ guilsinglright › fi fi fl fl endash – dagger † daggerdbl ‡ periodcentered · paragraph ¶ bullet • quotesinglbase ‚ quotedblbase „ quotedblright ” guillemotright » ellipsis … perthousand ‰ questiondown ¿ grave ` acute ´ circumflex ˆ tilde ˜ macron ¯ breve ˘ dotaccent ˙ dieresis ¨ ring ˚ cedilla ¸ hungarumlaut ˝ ogonek ˛ caron ˇ emdash — AE Æ ordfeminine ª Lslash Ł Oslash Ø OE Œ ordmasculine º ae æ dotlessi ı lslash ł oslash ø oe œ germandbls ß onesuperior ¹ logicalnot ¬ trademark ™ Eth Ð onehalf ½ plusminus ± Thorn Þ onequarter ¼ divide ÷ brokenbar ¦ degree ° thorn þ threequarters ¾ twosuperior ² registered ® minus − eth ð multiply × threesuperior ³ copyright © parenleftsuperior ⁽ parenrightsuperior ⁾ twodotenleader ‥ onedotenleader ․ nsuperior ⁿ ff ff ffi ffi ffl ffl parenleftinferior ₍ parenrightinferior ₎ colonmonetary ₡ figuredash ‒ oneeighth ⅛ threeeighths ⅜ fiveeighths ⅝ seveneighths ⅞ onethird ⅓ twothirds ⅔ zerosuperior ⁰ foursuperior ⁴ fivesuperior ⁵ sixsuperior ⁶ sevensuperior ⁷ eightsuperior ⁸ ninesuperior ⁹ zeroinferior ₀ oneinferior ₁ twoinferior ₂ threeinferior ₃ fourinferior ₄ fiveinferior ₅ sixinferior ₆ seveninferior ₇ eightinferior ₈ nineinferior ₉ Alpha Α alpha α Beta Β beta β Gamma Γ gamma γ delta δ Epsilon Ε epsilon ε Zeta Ζ zeta ζ Eta Η eta η Theta Θ theta θ Iota Ι iota ι Kappa Κ kappa κ Lambda Λ lambda λ Mu Μ Nu Ν nu ν Xi Ξ xi ξ Omicron Ο omicron ο Pi Π pi π Rho Ρ rho ρ Sigma Σ sigma σ Tau Τ tau τ Upsilon Υ upsilon υ Phi Φ phi ϕ Chi Χ chi χ Psi Ψ psi ψ omega ω theta1 ϑ phi1 φ sigma1 ς omega1 ϖ Upsilon1 ϒ universal ∀ existential ∃ suchthat ∋ asteriskmath ∗ congruent ≅ therefore ∴ perpendicular ⊥ similar ∼ second ″ minute ′ lessequal ≤ greaterequal ≥ infinity ∞ club ♣ diamond ♦ heart ♥ spade ♠ arrowboth ↔ arrowleft ← arrowup ↑ arrowright → arrowdown ↓ proportional ∝ partialdiff ∂ notequal ≠ equivalence ≡ approxequal ≈ carriagereturn ↵ aleph ℵ Ifraktur ℑ Rfraktur ℜ weierstrass ℘ circlemultiply ⊗ circleplus ⊕ emptyset ∅ intersection ∩ union ∪ propersuperset ⊃ reflexsuperset ⊇ notsubset ⊄ propersubset ⊂ reflexsubset ⊆ element ∈ notelement ∉ angle ∠ gradient ∇ product ∏ radical √ dotmath ⋅ logicaland ∧ logicalor ∨ arrowdblboth ⇔ arrowdblleft ⇐ arrowdblup ⇑ arrowdblright ⇒ arrowdbldown ⇓ lozenge ◊ angleleft 〈 angleright 〉 summation ∑ integral ∫ Euro € franc ₣ lira ₤ peseta ₧ afii61352 № estimated ℮ filledbox ■ H22073 □ H18543 ▪ H18551 ▫ triagup ▲ triagdn ▼ triagrt ► triaglf ◄ circle ○ H18533 ● invbullet ◘ invcircle ◙ openbullet ◦ smileface ☺ invsmileface ☻ sun ☼ female ♀ male ♂ musicalnote ♪ musicalnotedbl ♫ arrowupdn ↕ arrowupdnbse ↨ orthogonal ∟ revlogicalnot ⌐ integraltp ⌠ integralbt ⌡ house ⌂ exclamdbl ‼ underscoredbl ‗ IJ Ĳ ij ĳ napostrophe ŉ longs ſ dotlessj ȷ Eng Ŋ eng ŋ kgreenlandic ĸ Tbar Ŧ tbar ŧ Hbar Ħ hbar ħ Dcroat Đ dcroat đ Ldot Ŀ ldot ŀ afii00208 ― quotereversed ‛ minusplus ∓ circleminus ⊖ circledivide ⊘ circlecopyrt © equivasymptotic ≍ precedesequal ⪯ followsequal ⪰ lessmuch ≪ greatermuch ≫ precedes ≺ follows ≻ similarequal ≃ arrownortheast ↗ arrowsoutheast ↘ arrownorthwest ↖ arrowsouthwest ↙ prime ′ negationslash ̸ mapsto ↦ owner ∋ triangle △ triangleinv ▽ flat ♭ natural ♮ sharp ♯ latticetop ⊤ unionmulti ⊎ turnstileleft ⊢ turnstileright ⊣ floorleft ⌊ floorright ⌋ ceilingleft ⌈ ceilingright ⌉ bardbl ‖ arrowbothv ↕ arrowdblbothv ⇕ wreathproduct ≀ coproduct ∐ nabla ∇ unionsq ⊔ intersectionsq ⊓ subsetsqequal ⊑ supersetsqequal ⊒ vector ⃗ tie ⁀ slurbelow ‿ slurabove ⌢ harpoonleftup ↼ harpoonleftdown ↽ harpoonrightup ⇀ harpoonrightdown ⇁ triangleright ▹ triangleleft ◃ star ⋆ lscript ℓ scriptl ℓ epsilon1 ϵ rho1 ϱ pi1 ϖ diamondmath ⋄ square □ squaresolid ■ lessorequalslant ⩽ greaterorequalslant ⩾ hyphenchar - softhyphen - sfthyphen - middot · overscore ¯ Dslash Đ angbracketleft ⟨ angbracketright ⟩".split(" ").forEach((x, i, a) => { if (i & 1) NAMES[a[i - 1]] = x; });
Object.assign(NAMES, { space: " ", nbspace: " ", visiblespace: " ", compwordmark: "", Delta: "Δ", Omega: "Ω", mu: "µ" });
const ACCENTS = { acute: "\u0301", grave: "\u0300", circumflex: "\u0302", dieresis: "\u0308", tilde: "\u0303", ring: "\u030a", caron: "\u030c", cedilla: "\u0327", breve: "\u0306", ogonek: "\u0328", macron: "\u0304", dotaccent: "\u0307", hungarumlaut: "\u030b", commaaccent: "\u0326" };
function glyph(n) {
  if (n == ".notdef") return ""; let c = NAMES[n]; if (c != null) return c; if (n.length == 1) return n;
  let m = /^uni([\dA-F]{4})+$/.test(n) ? n.slice(3).match(/..../g).map(h => String.fromCharCode(parseInt(h, 16))).join("") : (m = /^u([\dA-F]{4,6})$/.exec(n)) ? char(parseInt(m[1], 16)) : null; if (m != null) return m;
  if (/^(paren|bracket|brace|angbracket|floor|ceiling|slash|backslash|vextend)\w*(tp|bt|mid|ex|vert)$/.test(n)) return "";
  if ((m = /^(.+?)(\..*|small|oldstyle|superior|inferior|big|Big|bigg|Bigg|text|display|alt|swash)$/.exec(n)) && (c = glyph(m[1])) != null) return m[2] == "small" ? c.toLowerCase() : c;
  if (n.includes("_")) { const p = n.split("_").map(glyph); return p.every(x => x != null) ? p.join("") : null; }
  if (ACCENTS[n.slice(1)] && /[A-Za-z]/.test(n[0])) return (n[0] + ACCENTS[n.slice(1)]).normalize("NFC");
  if ((m = /^(?:[a-z]{0,2}|cid|char|glyph|index)(\d{2,3})$/i.exec(n)) && !/^(g|gid|glyph|index|cid)\d/i.test(n) && m[1] > 31 && m[1] < 256) return decode(Uint8Array.of(+m[1]), "windows-1252");
  return null;
}
const STANDARD = Array(256).fill(""); { let i = 1; for (const [a, z] of [[32, 126], [161, 175], [177, 180], [182, 189], [191, 191], [193, 200], [202, 203], [205, 208], [225, 225], [227, 227], [232, 235], [241, 241], [245, 245], [248, 251]]) for (let c = a; c <= z; c++) STANDARD[c] = STD[i++]; }
const ding = c => c == 32 ? " " : { 0x25: "☎", 0x2a: "☛", 0x2b: "☞", 0x48: "★", 0x6c: "●", 0x6e: "■", 0x73: "▲", 0x74: "▼", 0x75: "◆", 0x77: "◗", 0xa8: "♣", 0xa9: "♦", 0xaa: "♥", 0xab: "♠", 0xd5: "→", 0xd6: "↔", 0xd7: "↕" }[c] ?? (c > 0xab && c < 0xb6 ? String.fromCharCode(0x2460 + c - 0xac) : c > 0xa0 ? String.fromCharCode(0x2761 + c - 0xa1) : c > 32 && c < 127 ? String.fromCharCode(0x2700 + c - 32) : "");
// Widths of the fonts that a file may use without bringing them: Helvetica and Times, space to ~, in units of 1/1000
const widths = s => s.split(" ").map(Number), HELV = widths("278 278 355 556 556 889 667 222 333 333 389 584 278 333 278 278 556 556 556 556 556 556 556 556 556 556 278 278 584 584 584 556 1015 667 667 722 722 667 611 778 722 278 500 667 556 833 722 778 667 778 722 667 611 722 667 944 667 667 611 278 278 278 469 556 222 556 556 500 556 556 278 556 556 222 222 500 222 833 556 556 556 556 333 500 278 556 500 722 500 500 500 334 260 334 584"),
  TIMES = widths("250 333 408 500 500 833 778 333 333 333 500 564 250 333 250 278 500 500 500 500 500 500 500 500 500 500 278 278 564 564 564 444 921 722 667 667 722 611 556 722 722 333 389 722 611 889 722 722 556 722 667 556 611 722 722 944 722 722 611 333 278 333 469 500 333 444 500 444 500 444 333 500 500 278 278 500 278 778 500 500 500 500 333 389 278 500 500 722 500 500 444 480 200 480 541");
// The characters of Adobe-Japan1 by number: the kanji of JIS X 0208 in their order from the browser's own table, all others as packed steps (see THIRD_PARTY.md).
let japan, japanBack;
function adobeJapan() {
  if (japan) return japan; japan = []; const b = inflate(unbase64(JAPAN)); let p = 0, c = 0; const num = () => { let v = 0, s = 0, x; do { x = b[p++]; v |= (x & 127) << s; s += 7; } while (x > 127); return v; };
  const one = () => { const v = num(); if (!v) { let s = ""; for (let n = num(); n--;) s += String.fromCodePoint(num()); return s; } c += v & 1 ? (v + 1) / 2 : -v / 2; return String.fromCodePoint(c); };
  while (japan.length < 1125) japan.push(one());
  for (let r = 0xb0; r < 0xf5; r++) for (let k = 0xa1; k < 0xff; k++) { const s = decode(Uint8Array.of(r, k), "euc-jp"); if (s.length == 1 && s != "\ufffd" && japan.length < 7478) japan.push(s); }
  while (p < b.length) japan.push(one()); return japan;
}
const cidOf = s => { if (!japanBack) { japanBack = new Map; adobeJapan().forEach((c, i) => { if (!japanBack.has(c)) japanBack.set(c, i); }); } return japanBack.get(s) ?? 1200; };

const value = b => { let v = 0; for (const c of b) v = v * 256 + c; return v; };
class CMap {  // code -> characters or number, as the file lists them
  constructor(b, chars) {
    this.one = new Map; this.many = []; this.spaces = []; this.vertical = false; const l = new Lexer(b), at = []; let last;
    const text = v => v instanceof Uint8Array ? v.length == 1 ? String.fromCharCode(v[0]) : decode(v, "utf-16be") : typeof v == "string" ? glyph(v) ?? "" : null;
    for (let t; (t = l.next()) != END;) {
      if (!(t instanceof Op)) { at.push(t); last = t; if (at.length > 3e5) at.length = 0; continue; }
      const n = t.n; if (/^begin(codespace|bf|cid)/.test(n)) { at.length = 0; continue; }
      if (n == "endcodespacerange") for (let i = 0; i + 1 < at.length; i += 2) this.spaces.push([at[i], at[i + 1]]);
      else if (n == "endbfchar") for (let i = 0; i + 1 < at.length; i += 2) this.one.set(value(at[i]), text(at[i + 1]));
      else if (n == "endcidchar") for (let i = 0; i + 1 < at.length; i += 2) this.one.set(value(at[i]), at[i + 1]);
      else if (n == "endbfrange" || n == "endcidrange") for (let i = 0; i + 2 < at.length; i += 3) { const a = value(at[i]), z = Math.min(value(at[i + 1]), a + 0xffff), v = at[i + 2]; if (Array.isArray(v)) v.forEach((x, k) => { if (a + k <= z) this.one.set(a + k, text(x)); }); else if (z - a < 3) { for (let k = a; k <= z; k++) this.one.set(k, step(chars ? text(v) : v, k - a)); } else this.many.push([a, z, chars ? text(v) : v]); }
      else if (n == "def" && at.at(-2) == "WMode") this.vertical = at.at(-1) == 1; else if (n == "usecmap") this.base = last;
      at.length = 0;
    }
    this.many.sort((a, b) => a[0] - b[0]); this.plain = !this.many.some((r, i, m) => i && r[0] <= m[i - 1][1]);
  }
  get(c) {
    const v = this.one.get(c); if (v !== undefined) return v; const m = this.many; let a = 0, z = m.length;
    if (this.plain) { while (a < z) { const k = a + z >> 1; if (m[k][1] < c) a = k + 1; else z = k; } return a < m.length && m[a][0] <= c ? step(m[a][2], c - m[a][0]) : undefined; }
    for (const r of m) if (c >= r[0] && c <= r[1]) return step(r[2], c - r[0]);
  }
}
const step = (v, k) => typeof v == "number" ? v + k : !k || !v ? v : v.length > 1 && v.codePointAt(v.length - 2) > 0xffff ? v.slice(0, -2) + char(v.codePointAt(v.length - 2) + k) : v.slice(0, -1) + String.fromCharCode(v.charCodeAt(v.length - 1) + k);

// What the font program itself says about its glyphs, when the file does not
const be16 = (b, p) => b[p] << 8 | b[p + 1], be32 = (b, p) => (b[p] << 24 | b[p + 1] << 16 | b[p + 2] << 8 | b[p + 3]) >>> 0;
function trueType(b) {
  const t = {}, r = { maps: [], name: null }; let left = 4e5; if (be32(b, 0) == 0x74746366) b = b.subarray(be32(b, 12)); const n = be16(b, 4); for (let i = 0; i < n && i < 64; i++) { const p = 12 + i * 16; t[latin(b.subarray(p, p + 4))] = b.subarray(be32(b, p + 8), be32(b, p + 8) + be32(b, p + 12)); }
  if (t["CFF "]) return cff(t["CFF "]);
  const c = t.cmap; if (c) for (let i = 0, k = be16(c, 2); i < k && i < 32; i++) {
    const s = c.subarray(be32(c, 8 + i * 8)), f = be16(s, 0), m = new Map;
    if (f == 0) for (let j = 0; j < 256; j++) m.set(j, s[6 + j]); else if (f == 6) for (let j = 0, a = be16(s, 6), z = be16(s, 8); j < z && 11 + j * 2 < s.length; j++) m.set(a + j, be16(s, 10 + j * 2));
    else if (f == 4) { const q = be16(s, 6); for (let j = 0; j < q; j += 2) { const z = be16(s, 14 + j), a = be16(s, 16 + q + j), d = be16(s, 16 + q * 2 + j), at = 16 + q * 3 + j, o = be16(s, at); if (at + 2 > s.length) break; for (let x = a; x <= z && x < 0xffff && left-- > 0; x++) { const g = o ? be16(s, at + o + (x - a) * 2) : x; if (g && (!o || at + o + (x - a) * 2 + 1 < s.length)) m.set(x, g + d & 0xffff); } } }
    else if (f == 12) for (let j = 0, z = Math.min(be32(s, 12), s.length / 12); j < z; j++) { const a = be32(s, 16 + j * 12), e = be32(s, 20 + j * 12), g = be32(s, 24 + j * 12); for (let x = a; x <= e && x < 0x110000 && left-- > 0; x++) m.set(x, g + x - a); }
    r.maps.push({ p: be16(c, 4 + i * 8), e: be16(c, 6 + i * 8), m });
  }
  const p = t.post; if (p && be32(p, 0) == 0x20000) { const k = be16(p, 32), s = []; for (let q = 34 + k * 2; q < p.length; q += p[q] + 1) s.push(latin(p.subarray(q + 1, q + 1 + p[q]))); r.name = g => { const i = g < k ? be16(p, 34 + g * 2) : 0; return i > 257 ? s[i - 258] : null; }; }
  const uni = r.maps.find(x => x.p == 3 && x.e == 10) ?? r.maps.find(x => x.p == 3 && x.e == 1) ?? r.maps.find(x => x.p == 0), back = new Map; if (uni) for (const [u, g] of uni.m) if (!back.has(g) || back.get(g) == "\u00a0") back.set(g, char(u)); r.char = g => back.get(g) ?? (r.name?.(g) ? glyph(r.name(g)) : null); return r;
}
function cff(b) {
  let p = b[2]; const index = () => { const n = be16(b, p), s = b[p + 2], out = []; if (!n) { p += 2; return out; } const at = i => { let v = 0; for (let k = 0; k < s; k++) v = v * 256 + b[p + 3 + i * s + k]; return v; }, base = p + 2 + (n + 1) * s; for (let i = 0; i < n; i++) out.push(b.subarray(base + at(i), base + at(i + 1))); p = base + at(n); return out; };
  const dict = d => { const o = {}; let a = []; for (let i = 0; i < d.length;) { const c = d[i++]; if (c < 22) { o[c == 12 ? 1200 + d[i++] : c] = a; a = []; } else if (c == 28) a.push(be16(d, i) << 16 >> 16), i += 2; else if (c == 29) a.push(be32(d, i) | 0), i += 4; else if (c == 30) { while (i < d.length && (d[i] & 15) != 15) i++; i++; a.push(0); } else a.push(c < 247 ? c - 139 : c < 251 ? (c - 247) * 256 + d[i++] + 108 : -(c - 251) * 256 - d[i++] - 108); } return o; };
  index(); const top = dict(index()[0]), strings = index(), sid = i => i < 391 ? STD[i] : strings[i - 391] ? latin(strings[i - 391]) : ".notdef"; p = top[17][0]; const count = be16(b, p), set = [0], cs = top[15]?.[0] ?? 0;
  if (cs > 2) { p = cs; const f = b[p++]; while (set.length < count && p < b.length) { const s = be16(b, p); p += 2; let k = 0; if (f) { k = f == 1 ? b[p++] : be16(b, p); if (f == 2) p += 2; } for (let i = 0; i <= k; i++) set.push(s + i); } } else for (let i = 1; i < count; i++) set.push(i);
  if (top[1230]) return { cid: g => set[g], japan: latin(strings[top[1230][1] - 391] ?? []) == "Japan1", char: () => null };
  const enc = Array(256).fill(null), e = top[16]?.[0] ?? 0; if (e > 1) { p = e; const f = b[p++], n = b[p++]; let g = 1; for (let i = 0; i < n; i++) if (f & 127) { const a = b[p++], z = b[p++]; for (let k = 0; k <= z; k++) enc[a + k & 255] = sid(set[g++]); } else enc[b[p++]] = sid(set[g++]); if (f & 128) for (let n = b[p++]; n--; p += 3) enc[b[p]] = sid(be16(b, p + 1)); } else STANDARD.forEach((s, i) => enc[i] = s || null);
  return { enc, char: g => glyph(sid(set[g] ?? 0)) };
}
const type1 = b => { const t = latin(b.subarray(0, 2e4)), enc = Array(256).fill(null); if (/\/Encoding\s+StandardEncoding/.test(t)) return { enc: STANDARD }; for (const m of t.matchAll(/dup\s+(\d+|8#[0-7]+)\s*\/(\S+)\s+put/g)) enc[(m[1][1] == "#" ? parseInt(m[1].slice(2), 8) : m[1]) & 255] = m[2]; return { enc }; };

// The encodings that every reader has to know. The browser's decoders know them too.
const KNOWN = [[/^UniJIS.*UTF16|^Uni\w+-UTF16/, "utf-16be", b => b >= 0xd8 && b < 0xdc ? 4 : 2], [/^Uni\w+-UCS2/, "utf-16be", () => 2], [/^Uni\w+-UTF8/, "utf-8", b => b < 128 ? 1 : b < 224 ? 2 : b < 240 ? 3 : 4], [/^Uni\w+-UTF32/, "utf-32", () => 4], [/RKSJ/, "shift_jis", b => b < 128 || b > 159 && b < 224 || b > 252 ? 1 : 2], [/^EUC-[HV]$/, "euc-jp", b => b < 128 ? 1 : 2],
  [/^(GB|GBK\w*|GBKp)-EUC|^GBK/, "gb18030", b => b < 129 ? 1 : 2], [/^(B5pc|ETen|ETenms|HKscs)/, "big5", b => b < 129 ? 1 : 2], [/^(KSC|KSCms|KSCpc)/, "euc-kr", b => b < 129 ? 1 : 2], [/^(H|V|Ext-[HV]|Add-[HV])$/, "jis", () => 2]];
// Signs that a text model knows better by their usual code: forms for vertical lines, radicals, ligatures, letters of sign fonts
const usual = s => /[\u2e80-\u2fd5\ufb00-\ufb06\ufe10-\ufe19\ufe30-\ufe44\u00a0\ue000-\uf8ff\u2010\u00ad]/.test(s) ? s.replace(/[\u2e80-\u2fd5\ufb00-\ufb06\ufe10-\ufe19\ufe30-\ufe44]/g, c => STRAIGHT[c] ?? c.normalize("NFKC")).replace(/\u00a0/g, " ").replace(/\u2010/g, "-").replace(/[\uf000-\uf0ff]/g, c => sign("wing", c.charCodeAt(0))) : s;
const STRAIGHT = { "︑": "、", "︒": "。", "︙": "…", "︰": "‥", "︱": "―", "︲": "–", "︵": "（", "︶": "）", "︷": "｛", "︸": "｝", "︹": "〔", "︺": "〕", "︻": "【", "︼": "】", "︽": "《", "︾": "》", "︿": "〈", "﹀": "〉", "﹁": "「", "﹂": "」", "﹃": "『", "﹄": "』" };

const GAZETTE = Object.fromEntries([..."0123456789"].map((c, i) => [(0xe88a + i).toString(16), c]).concat([["ea75", ","], ["e61c", "－"], ["e007", ""], ["e02d", ""]]));  // codes of its own in the fonts of the official gazette
class Font {
  constructor(pdf, d) {
    const G = x => pdf.get(x), sub = G(d.Subtype); this.seen = new Map; this.pdf = pdf; this.size = 1; this.width = {}; this.none = 0; this.name = String(G(d.BaseFont) ?? ""); this.unknown = 0;
    const tu = G(d.ToUnicode); if (tu instanceof Stream) this.uni = new CMap(pdf.data(tu, 16 * MB), true);
    if (sub == "Type0") return this.composite(G(G(d.DescendantFonts)?.[0]) ?? {}, G(d.Encoding));
    const desc = G(d.FontDescriptor) ?? {}, file = this.program(desc), enc = G(d.Encoding), flags = G(desc.Flags) ?? 0, first = G(d.FirstChar) ?? 0, w = G(d.Widths); let base = null, diff = [];
    if (typeof enc == "string") base = enc; else if (isDict(enc)) { base = G(enc.BaseEncoding); let c = 0; for (const x of G(enc.Differences) ?? []) { const v = G(x); if (typeof v == "number") c = v; else if (typeof v == "string") diff[c++ & 255] = v; } }
    const symbol = /symbol/i.test(this.name), signs = /wingding|webding/i.test(this.name), dingbats = /dingbat/i.test(this.name), table = base == "MacRomanEncoding" ? "macintosh" : "windows-1252", maps = file?.maps, sym = maps?.find(m => m.p == 3 && m.e == 0) ?? (maps?.some(m => m.p == 3 && m.e == 1) ? null : maps?.find(m => m.p == 1));
    this.char = c => {
      const n = diff[c] ?? (base ? null : file?.enc?.[c]); if (n) { const g = glyph(n); if (g != null) return g; }
      if (dingbats) return ding(c); if (signs) return sign("wing", c); if (symbol && !base) return SYMBOL[c - 32] ?? "";
      if (sym && (flags & 4 || !base) && file.char) { const g = sym.m.get(0xf000 + c) ?? sym.m.get(c); const u = g ? file.char(g) : null; if (u) return u; }
      if (n && !/^(\.notdef|space)$/.test(n)) return null; if (file?.enc && !base && !diff.length) return null; if (!base && !file && !(flags & 32) && STANDARD[c]) return glyph(STANDARD[c]);
      return c < 32 ? null : decode(Uint8Array.of(c), table);
    };
    const own = /cour|mono/i.test(this.name) ? null : /helv|arial|sans/i.test(this.name) ? HELV : TIMES, miss = G(desc.MissingWidth); this.w = c => (Array.isArray(w) ? G(w[c - first]) : null) ?? miss ?? (own ? own[c - 32] ?? 556 : 600);
    this.unit = .001; if (sub == "Type3") { const m = (G(d.FontMatrix) ?? []).map(G), box = (G(d.FontBBox) ?? []).map(G), k = Math.abs(m[3] ?? .001); this.unit = m[0] || .001; if (k < .0005 || k > .002) this.size = Math.min(100, Math.abs((box[3] ?? 0) - (box[1] ?? 0)) * k || Math.max(...(w ?? [1]).map(x => +G(x) || 0)) * k) || 1; }
  }
  program(d) { const s = this.pdf.get(d.FontFile2) ?? this.pdf.get(d.FontFile3) ?? this.pdf.get(d.FontFile); if (!(s instanceof Stream) || this.uni && this.uni.one.size + this.uni.many.length > 3) return null; try { const b = this.pdf.data(s, 32 * MB); return b[0] == 1 && b[1] == 0 && b[2] < 5 ? cff(b) : b[0] == 37 || b[0] == 128 ? type1(b) : trueType(b); } catch { return null; } }
  composite(d, enc) {
    const G = x => this.pdf.get(x), info = G(d.CIDSystemInfo) ?? {}, order = latin(G(info.Ordering) ?? []), str = typeof enc == "string" ? enc : "", desc = G(d.FontDescriptor) ?? {}; this.unit = .001;
    const own = enc instanceof Stream ? new CMap(this.pdf.data(enc, 16 * MB)) : null, name = str || own?.base || G(enc?.d?.UseCMap) || "", known = KNOWN.find(k => typeof name == "string" && k[0].test(name)); this.vertical = /V$/.test(str) || !!own?.vertical || own != null && G(enc.d.WMode) == 1;
    const many = own?.spaces.filter(s => s[0] instanceof Uint8Array && s[1] instanceof Uint8Array) ?? []; this.long = (b, p) => { for (const [a, z] of many) { let i = 0; while (i < a.length && b[p + i] >= a[i] && b[p + i] <= z[i]) i++; if (i == a.length) return i; } return known ? known[2](b[p]) : many.length ? Math.min(...many.map(s => s[0].length)) : 2; };
    const read = (c, n) => { if (!known) return null; const b = new Uint8Array(n); for (let i = n; i--; c = Math.floor(c / 256)) b[i] = c & 255; if (known[1] == "utf-32") return char(value(b)); const s = known[1] == "jis" ? decode(b.map(x => x | 128), "euc-jp") : decode(b, known[1]); return s.includes("\ufffd") ? null : s; };
    let file; const program = () => file ??= this.program(desc) ?? {}, map = G(d.CIDToGIDMap), gids = map instanceof Stream ? this.pdf.data(map) : null, japanese = /^Japan/.test(order);
    const cid = (c, n) => { const v = own?.get(c); if (typeof v == "number") return v; const s = read(c, n); return s ? japanese ? c > 31 && c < 127 && /HW|^(90ms-|RKSJ|Ext|Add|78|EUC)/.test(name) ? c + 199 : cidOf(s) : c : c; }; this.cid = cid;
    this.char = (c, n) => { const s = read(c, n); if (s) return s; const i = cid(c, n), f = japanese ? null : program(); if (japanese || f.japan) return adobeJapan()[i] ?? null; const g = gids ? be16(gids, i * 2) || i : i; return f.char?.(g) ?? null; };
    const list = (a, k) => { const m = new Map, r = []; a = G(a) ?? []; for (let i = 0; i < a.length;) { const c = G(a[i]), x = G(a[i + 1]); if (Array.isArray(x)) { for (let j = 0; j + k <= x.length; j += k) m.set(c + j / k, k == 1 ? G(x[j]) : x.slice(j, j + k).map(G)); i += 2; } else { r.push([c, x, k == 1 ? G(a[i + 2]) : a.slice(i + 2, i + 2 + k).map(G)]); i += 2 + k; } } return c => m.get(c) ?? r.find(q => c >= q[0] && c <= q[1])?.[2]; };
    const w = list(d.W, 1), dw = G(d.DW) ?? 1000; this.w = (c, n) => w(cid(c, n)) ?? dw; if (this.vertical) { const w2 = list(d.W2, 3), dw2 = (G(d.DW2) ?? [880, -1000]).map(G); this.down = (c, n) => { const v = w2(cid(c, n)); return v ? [v[0], v[1], v[2]] : [dw2[1], null, dw2[0]]; }; }
  }
  // One code: its characters, its width and, for vertical writing, how far it goes down
  get(c, n) {
    let g = this.seen.get(c + n * 2 ** 32); if (g) return g; let s = this.uni?.get(c); if (s && /^[\0-\x1f\ufffd\ufffe\uffff]+$/.test(s)) s = /^[\t\n\r]$/.test(s) ? " " : null;
    if (s == null) { try { s = this.char(c, n); } catch { s = null; } } const lost = s == null; if (s && s.length > 40) s = s.slice(0, 40); s = usual(s ?? "\ufffd"); if (/^[\ue000-\uefff]$/.test(s) && /DFHS|MFHS/.test(this.name)) s = GAZETTE[s.charCodeAt(0).toString(16)] ?? s; if (/^[\uf000-\uf0ff]$/.test(s) && /symbol/i.test(this.name)) s = sign("symbol", s.charCodeAt(0));
    const w = +this.w(c, n) || 0; g = { s, w: w * this.unit, down: this.down?.(c, n), lost }; this.seen.set(c + n * 2 ** 32, g); return g;
  }
}

// --- PDF: where the characters of a page stand, and the lines drawn between them
const times = (a, b) => [a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3], a[2] * b[0] + a[3] * b[2], a[2] * b[1] + a[3] * b[3], a[4] * b[0] + a[5] * b[2] + b[4], a[4] * b[1] + a[5] * b[3] + b[5]];
const cjk = c => c > 0x2e7f && (c < 0xa4d0 || c > 0xabff && c < 0xd7a4 || c > 0xf8ff && c < 0xfb00 || c > 0xfe2f && c < 0xffef || c > 0x1ffff);
// What belongs between two characters: nothing, a space, or null when they are apart
function between(a, b, gap, spaces) {
  const x = a.codePointAt(a.length - 1), y = b.codePointAt(0), wide = cjk(x), both = wide && cjk(y);
  if (spaces) return gap < (spaces > 4 ? 1.6 : 2.6) ? spaces < 0 ? "　" : " " : null;
  if (gap > (both ? 1 : .95)) return null; return both || wide || cjk(y) ? gap > .7 ? " " : "" : gap > .16 ? " " : "";
}
const spoken = t => t[0] == 254 && t[1] == 255 ? decode(t.subarray(2), "utf-16be") : t[0] == 239 && t[1] == 187 ? decode(t.subarray(3)) : decode(t, "windows-1252");  // a string for people
class Page {
  constructor(pdf, p, fonts, hidden) {
    const G = x => pdf.get(x), nums = (x, d) => { const a = (G(x) ?? []).map?.(G); return Array.isArray(a) && a.length > 3 && a.every(v => typeof v == "number") ? a : d; };
    this.pdf = pdf; this.fonts = fonts; this.hidden = hidden; this.spans = [[], [], [], [], []]; this.lines = []; this.last = null; this.count = 0; this.lost = 0; this.pictures = 0; this.steps = 0; this.until = performance.now() + 15e3;
    let m = nums(p.MediaBox, [0, 0, 612, 792]), c = nums(p.CropBox, m); const box = [Math.min(c[0], c[2]), Math.min(c[1], c[3]), Math.max(c[0], c[2]), Math.max(c[1], c[3])], w = box[2] - box[0] || 612, h = box[3] - box[1] || 792, r = ((G(p.Rotate) ?? 0) / 90 & 3);
    this.w = r & 1 ? h : w; this.h = r & 1 ? w : h; this.base = [[1, 0, 0, -1, -box[0], box[3]], [0, 1, 1, 0, -box[1], -box[0]], [-1, 0, 0, 1, box[2], -box[1]], [0, -1, -1, 0, box[3], box[2]]][r];
  }
  async read(p) {
    const parts = [].concat(this.pdf.get(p.Contents) ?? []).map(x => this.pdf.data(this.pdf.get(x))), all = new Uint8Array(parts.reduce((n, b) => n + b.length + 1, 0)); let at = 0; for (const b of parts) { all.set(b, at); at += b.length; all[at++] = 10; }
    const g = { m: this.base, font: null, size: 0, tc: 0, tw: 0, tz: 1, tl: 0, ts: 0 }; await this.run(all, this.pdf.get(p.Resources) ?? {}, g, 0);
    for (const a of this.pdf.get(p.Annots) ?? []) try { await this.note(this.pdf.get(a), g); } catch {}
  }
  async note(a, g) {  // the filled-in fields of forms, and text written onto the page
    const G = x => this.pdf.get(x); if (!isDict(a) || !/^(Widget|FreeText|Stamp)$/.test(G(a.Subtype)) || G(a.F) & 2) return;
    const own = k => G(a[k] ?? G(a.Parent)?.[k]), button = own("FT") == "Btn", r = (G(a.Rect) ?? []).map(G), left = Math.min(r[0], r[2]), low = Math.min(r[1], r[3]), wide = Math.abs(r[2] - r[0]), high = Math.abs(r[3] - r[1]), before = this.count;
    if (button) { if (!(own("Ff") & 65536)) this.write(/^(Off)?$/.test(G(a.AS) ?? own("V") ?? "") ? "☐" : "☑", left, low, wide, high, g); return; }
    let s = G(G(a.AP)?.N); if (isDict(s)) s = G(s[G(a.AS)]);
    if (s instanceof Stream) {
      const b = (G(s.d.BBox) ?? [0, 0, 1, 1]).map(G), m = (G(s.d.Matrix) ?? [1, 0, 0, 1, 0, 0]).map(G), xs = [b[0], b[2]].flatMap(x => [b[1], b[3]].map(y => x * m[0] + y * m[2] + m[4])), ys = [b[0], b[2]].flatMap(x => [b[1], b[3]].map(y => x * m[1] + y * m[3] + m[5]));
      const x0 = Math.min(...xs), y0 = Math.min(...ys), sx = wide / (Math.max(...xs) - x0) || 1, sy = high / (Math.max(...ys) - y0) || 1;
      await this.form(s, { ...g, m: times([sx, 0, 0, sy, left - x0 * sx, low - y0 * sy], g.m) }, {}, 1);
    }
    if (this.count > before || !own("FT")) return; const v = [].concat(own("V") ?? []).map(G).map(v => v instanceof Uint8Array ? spoken(v) : typeof v == "string" ? v : "").filter(v => v).join("、"); if (v) this.write(v, left, low, wide, high, g);  // a value that no program has drawn yet
  }
  write(s, x, y, w, h, g) {
    const rows = s.slice(0, 1e4).split(/\r\n?|\n/), size = Math.max(3, Math.min(10, h / rows.length * .8)), [a, b, c, d, e, f] = g.m; let v = y + h - (h - rows.length * size * 1.2) / 2 - size; this.last = null;
    for (const row of rows) { const step = Math.min(size * .6, w / row.length); [...row].forEach((k, i) => { const u = x + i * step; this.put({ s: k }, u * a + v * c + e, u * b + v * d + f, a, b, step, size, false, 0); }); v -= size * 1.2; }
  }
  async form(s, g, res, depth) { const m = (this.pdf.get(s.d.Matrix) ?? []).map?.(x => this.pdf.get(x)); await this.run(this.pdf.data(s), this.pdf.get(s.d.Resources) ?? res, { ...g, m: m?.length == 6 && m.every(v => typeof v == "number") ? times(m, g.m) : g.m }, depth + 1); }
  off(x) { const n = x instanceof Ref ? x.n : -1, d = this.pdf.get(x); return this.hidden.has(n) || !!d && d.Type == "OCMD" && [].concat(this.pdf.get(d.OCGs) ?? []).length > 0 && [].concat(this.pdf.get(d.OCGs)).every(o => o instanceof Ref && this.hidden.has(o.n)); }
  async run(b, res, g, depth) {
    if (depth > 12) return; const l = new Lexer(b), G = x => this.pdf.get(x), a = [], stack = [], marks = []; let tm = [1, 0, 0, 1, 0, 0], lm = tm, path = [], sub = null, x0 = 0, y0 = 0, dark = 0;
    const move = (x, y) => { lm = times([1, 0, 0, 1, x, y], lm); tm = lm; }, point = (x, y) => [x * g.m[0] + y * g.m[2] + g.m[4], x * g.m[1] + y * g.m[3] + g.m[5]];
    const show = s => {
      if (this.last) this.last.track = 0;
      const f = g.font; if (!f || !(s instanceof Uint8Array) || dark) return; const m = times([g.size * g.tz, 0, 0, g.size, 0, g.ts], times(tm, g.m)), n = s.length, dv = f.vertical; let t = 0; const ax = m[0] / (g.size * g.tz || 1), ay = m[1] / (g.size * g.tz || 1), bx = m[2] / (g.size || 1), by = m[3] / (g.size || 1), size = Math.abs(g.size) * Math.hypot(bx, by) * f.size;
      for (let p = 0; p < n;) {
        const k = f.long ? Math.min(f.long(s, p), n - p) : 1; let c = 0; for (let i = 0; i < k; i++) c = c * 256 + s[p + i]; p += k; const q = f.get(c, k), space = (k == 1 && c == 32 ? g.tw : 0) + g.tc;
        if (dv) { const d = q.down, down = -d[0] / 1000 * g.size, side = d[1] == null ? 0 : (d[1] / 1000 - q.w / 2) * g.size; this.put(q, m[4] - t * bx - side * ax, m[5] - t * by - side * ay, -bx, -by, down, size, true, -space); t += down - space; }
        else { const w = q.w * g.size * g.tz; this.put(q, m[4] + t * ax, m[5] + t * ay, ax, ay, w, size, false, g.tc * g.tz); t += w + space * g.tz; }
      }
      tm = dv ? times([1, 0, 0, 1, 0, -t], tm) : times([1, 0, 0, 1, t, 0], tm);
    };
    const close = () => { if (sub?.length > 1) path.push(sub); sub = null; }, paint = (stroke, fill) => {
      close(); if (this.lines.length < 12000 && !dark) for (const s of path) {
        const xs = s.map(p => p[0]), ys = s.map(p => p[1]), x = Math.min(...xs), X = Math.max(...xs), y = Math.min(...ys), Y = Math.max(...ys);
        if (Math.min(X - x, Y - y) < 2.6 && (!stroke || s.length > 2 || fill)) { if (Y - y < X - x) { if (X - x > 3) this.lines.push([1, (y + Y) / 2, x, X]); } else if (Y - y > 3) this.lines.push([0, (x + X) / 2, y, Y]); }
        else if (stroke) for (let i = 1; i < s.length && i < 200; i++) { const [a, b] = s[i - 1], [c, d] = s[i]; if (Math.abs(b - d) < .7 && Math.abs(a - c) > 3) this.lines.push([1, (b + d) / 2, Math.min(a, c), Math.max(a, c)]); else if (Math.abs(a - c) < .7 && Math.abs(b - d) > 3) this.lines.push([0, (a + c) / 2, Math.min(b, d), Math.max(b, d)]); }
      } path = [];
    };
    const N = i => typeof a[i] == "number" ? a[i] : 0;
    for (let o; (o = l.next()) != END;) {
      if (!(o instanceof Op)) { if (a.length < 99) a.push(o); continue; }
      if (!(++this.steps & 1023)) { if (performance.now() > this.until || this.count > 4e5) { this.cut = true; return; } await breathe(); }
      switch (o.n) {
        case "q": if (stack.length < 500) stack.push(g); g = { ...g }; break; case "Q": g = stack.pop() ?? g; break; case "cm": if (a.length > 5) g.m = times([N(0), N(1), N(2), N(3), N(4), N(5)], g.m); break;
        case "BT": tm = lm = [1, 0, 0, 1, 0, 0]; break; case "Tf": g.font = this.font(res, a[0]); g.size = N(1); break;
        case "Td": move(N(0), N(1)); break; case "TD": g.tl = -N(1); move(N(0), N(1)); break; case "Tm": tm = lm = [N(0), N(1), N(2), N(3), N(4), N(5)]; break; case "T*": move(0, -g.tl); break;
        case "Tc": g.tc = N(0); break; case "Tw": g.tw = N(0); break; case "Tz": g.tz = N(0) / 100 || 1; break; case "TL": g.tl = N(0); break; case "Ts": g.ts = N(0); break;
        case "Tj": show(a[0]); break; case "'": move(0, -g.tl); show(a[0]); break; case '"': g.tw = N(0); g.tc = N(1); move(0, -g.tl); show(a[2]); break;
        case "TJ": if (Array.isArray(a[0])) for (const x of a[0]) if (typeof x == "number") { const t = -x / 1000 * g.size; tm = g.font?.vertical ? times([1, 0, 0, 1, 0, t], tm) : times([1, 0, 0, 1, t * g.tz, 0], tm); } else show(x); break;
        case "m": if (path.length < 5000) close(); sub = [point(x0 = N(0), y0 = N(1))]; break; case "l": sub?.push(point(N(0), N(1))); break; case "c": case "v": case "y": if (sub) { sub.push(point(N(a.length - 2), N(a.length - 1))); sub.push([NaN, NaN], sub.at(-1)); sub.length = Math.min(sub.length, 400); } break; case "h": if (sub) sub.push(sub[0]); break;
        case "re": { close(); const [x, y, w, h] = [N(0), N(1), N(2), N(3)]; if (path.length < 5000) path.push([point(x, y), point(x + w, y), point(x + w, y + h), point(x, y + h), point(x, y)]); break; }
        case "S": paint(true, false); break; case "s": if (sub) sub.push(sub[0]); paint(true, false); break; case "f": case "F": case "f*": paint(false, true); break; case "B": case "B*": case "b": case "b*": paint(true, true); break; case "n": path = []; sub = null; break;
        case "gs": { const s = G(G(res.ExtGState)?.[a[0]]), f = G(s?.Font); if (Array.isArray(f)) { g.font = this.load(f[0]); g.size = +G(f[1]) || 0; } break; }
        case "BMC": case "BDC": { const d = typeof a[1] == "string" ? G(res.Properties)?.[a[1]] : a[1], v = G(d), t = v?.ActualText != null ? G(v.ActualText) : null; marks.push([dark, this.actual]); if (a[0] == "OC" && this.off(d)) dark = 1; if (t instanceof Uint8Array) this.actual = { s: spoken(t) }; break; }
        case "EMC": { const k = marks.pop(); if (k) [dark, this.actual] = k; break; }
        case "Do": { const r = G(res.XObject)?.[a[0]], x = G(r); if (!(x instanceof Stream) || dark || x.d.OC && this.off(x.d.OC)) break; if (G(x.d.Subtype) == "Image") this.pictures++; else if (G(x.d.Subtype) == "Form") { await this.form(x, g, res, depth); if (this.cut) return; } break; }
        case "BI": this.pictures++; picture(l, G(res.ColorSpace)); break;
      }
      a.length = 0;
    }
  }
  font(res, n) { const r = this.pdf.get(this.pdf.get(res.Font)?.[n]); return r ? this.load(this.pdf.get(res.Font)[n]) : null; }
  load(r) { const key = r instanceof Ref ? r.n : r; let f = this.fonts.get(key); if (!f) { try { f = new Font(this.pdf, this.pdf.get(r) ?? {}); } catch { f = new Font(this.pdf, {}); } this.fonts.set(key, f); } return f; }
  // One character. Coordinates are turned so that u runs along the line and v from line to line, whichever way the text goes.
  put(q, x, y, dx, dy, w, size, vertical, track) {
    this.count++; let s = q.s; const act = this.actual; if (act) { s = act.done ? "" : usual(act.s); act.done = true; } if (w < 0) w = -w, x -= w * dx, y -= w * dy;
    const len = Math.hypot(dx, dy); w *= len; track = track > 0 ? track * len : 0; if (!(size > .5) || x < -size || y < -size || x > this.w + size || y > this.h + size) return; if (q.lost && !act) this.lost++;
    const d = Math.abs(dy) < .17 * len ? dx > 0 ? 0 : 2 : Math.abs(dx) < .17 * len ? dy > 0 ? 1 : 3 : 4; let u = d == 0 || d == 4 ? x : d == 1 ? y : d == 2 ? -x : -y, v = d == 0 || d == 4 ? y : d == 1 ? -x : d == 2 ? -y : x; if (vertical) v += .38 * size;
    let c = this.last; if (c && (c.d != d || c.f != size || Math.abs(c.v - v) > .12 * size || !c.c.length && s.trim())) c = this.last = null;
    if (!s.trim()) { if (c && s) { c.space += s == "\u3000" ? -1 : 1; c.b = Math.max(c.b, u + w); } return; }
    if (c) {
      const gap = (u - c.u1 - (c.track < (cjk(s.codePointAt(0)) && cjk(c.c.at(-1).codePointAt(0)) ? 2 : .6) * size ? c.track : 0)) / size; if (gap < -.45) { if (c.c.at(-1) == s && Math.abs(u - c.x.at(-1)) < .2 * size) return; c = null; }
      else { const t = between(c.c.at(-1), s, gap, c.space); if (t == null) c = null; else { c.c.push(t + s); c.x.push(u); c.e.push(c.u1 = c.b = u + w); c.space = 0; c.track = track; return; } }
    }
    this.last = { d, f: size, size, v, c: [s], x: [u], e: [u + w], u1: u + w, b: u + w, space: 0, track }; this.spans[d].push(this.last);
  }
}
function picture(l, spaces) {  // an image written into the page: skip to its end
  const d = {}; for (let k; (k = l.next()) != END && !(k instanceof Op);) d[k] = l.next(); const b = l.b, G = (a, c) => d[a] ?? d[c]; l.p++; let n = 0;
  if (!G("Filter", "F") && typeof G("ColorSpace", "CS") != "object") { const c = { G: 1, DeviceGray: 1, RGB: 3, DeviceRGB: 3, CMYK: 4, DeviceCMYK: 4 }[G("ColorSpace", "CS")] ?? 1; n = Math.ceil(G("Width", "W") * (G("ImageMask", "IM") ? 1 : c * (G("BitsPerComponent", "BPC") ?? 1)) / 8) * G("Height", "H") || 0; }
  for (let i = find(b, "EI", l.p + n); i >= 0; i = find(b, "EI", i + 1)) if ((KIND[b[i - 1]] == 1 || i == l.p + n) && (i + 2 >= b.length || KIND[b[i + 2]] == 1) && b.subarray(i + 3, i + 13).every(c => c > 31 && c < 127 || KIND[c] == 1 && c)) { l.p = i + 2; return; }
  l.p = b.length;
}

// --- PDF: from places to reading order. A piece is a run of characters on one line {x0, x1, v: its baseline, size, c, x, e}, or a box {x0, x1, y0, y1, box: text}.
const LISTED = /^(?:[(（〔［\[]?[\d０-９一二三四五六七八九十a-zA-Zア-ンⅰ-ⅻⅠ-Ⅻ]{1,3}[)）〕］\].．、,:：]?|第[\d０-９一二三四五六七八九十百]+[章節条項編部号]|[・•●○◯■□◆◇※★☆►▶➢✓✔☐☑▪–—\-*]|[①-⑳㉑-㉟❶-❿]|注\d*[)）]?|[(（]注\d*[)）]|[\d０-９]+(?:[.．\-－][\d０-９]+)+)$/, START = /^(?:[(（][\d０-９一二三四五六七八九十a-zア-ン]{1,3}[)）]|第[\d０-９一二三四五六七八九十百]+[章節条項編]|[〇・•●○◯■□◆◇※★☆►▶➢✓✔☐☑▪]|[①-⑳❶-❿]|[\d０-９]{1,2}[.．)）、　 ]|[ア-ン一二三四五六七八九十][.．、　]|[–—\-*] )/;
const median = a => a.length ? a.sort((x, y) => x - y)[a.length >> 1] : 0;
const top = p => p.box != null ? p.y0 : p.v - .8 * p.size, bottom = p => p.box != null ? p.y1 : p.v + .15 * p.size, words = p => p.box ?? (p.text ??= forwards(p.c.join("")));
// Arabic and Hebrew stand from right to left; numbers and Latin words between them do not.
const forwards = s => !/[\u0590-\u08ff\ufb1d-\ufdfb\ufe70-\ufefc]/.test(s) ? s : turn(s).replace(/[0-9A-Za-zÀ-ž](?:[^\u0590-\u08ff\ufb1d-\ufefc]*[0-9A-Za-zÀ-ž])?/g, turn), turn = s => [...s].reverse().map(c => "()[]{}<>«»"[")(][}{><»«".indexOf(c)] ?? c).join("");
const merge = (a, b, s) => { a.c.push(s + b.c[0], ...b.c.slice(1)); a.x.push(...b.x); a.e.push(...b.e); a.x1 = Math.max(a.x1, b.x1); a.text = null; };

// Pieces written one after the other in the file, but next to each other on the page, become one; so do raised figures and readings above kanji.
function gather(spans, em, lines = []) {
  let ps = spans.map(s => ({ x0: s.x[0], x1: s.u1, v: s.v, size: s.size, c: s.c, x: s.x, e: s.e, space: s.space })); if (ps.length < 2) return ps;
  const near = 8, bins = new Map, at = v => Math.floor(v / near), file = p => { const k = at(p.v); (bins.get(k) ?? bins.set(k, []).get(k)).push(p); }; for (const p of ps) if (p.size > em * .3) file(p);
  const around = (v, d) => { const out = []; for (let k = at(v - d); k <= at(v + d); k++) { const b = bins.get(k); if (b) out.push(...b); } return out; };
  const small = ps.filter(p => p.c.length < 24 && p.size < em * 1.5), gone = new Set;
  if (ps.length < 20000) for (const p of small) {
    let best = null, gap = 1; for (const q of around(p.v, 24)) {
      if (q == p || gone.has(q) || p.size > q.size * .82 || q.size > p.size * 4) continue; const up = (q.v - p.v) / q.size;
      if (up > .7 && up < 1.75 && p.size < q.size * .64 && /^[ぁ-ゖァ-ヶー・ 　]+$/.test(words(p)) && (p.x0 + p.x1) / 2 > q.x0 && (p.x0 + p.x1) / 2 < q.x1) {  // the reading of a word
        let k = q.x.findLastIndex(x => x < p.x1 - p.size * .3); if (k < 0 || !/[\u3400-\u9fff々]/.test(q.c[k])) { gone.add(p); best = null; break; } q.c[k] += `（${words(p).replace(/\s/g, "")}）`; q.text = null; gone.add(p); best = null; break;
      }
      if (up < -.35 || up > .85) continue; const g = Math.min(Math.abs(p.x0 - q.x1), Math.abs(q.x0 - p.x1)) / q.size; if (g < .35 && g < gap) best = q, gap = g;
    }
    if (best && !gone.has(p)) { if ((best.v - p.v) / best.size > .22 && /^[-−+\d.,]+$/.test(words(p)) && Math.abs(p.x0 - best.x1) / best.size < .35 && /[\w)\]]$/.test(words(best))) p.c[0] = "^" + p.c[0], p.text = null; p.v = best.v; p.script = true; }
  }
  ps = ps.filter(p => !gone.has(p) && !p.c.every(c => c.trim() == "\ufffd")).sort((a, b) => a.v - b.v); const rows = []; let r = null;
  for (const p of ps) { if (!r || p.v - r.v > .22 * Math.min(p.size, r.size) && !(p.v - r.last < .05)) rows.push(r = { v: p.v, size: p.size, list: [] }); r.list.push(p); r.last = p.v; if (p.size > r.size) r.size = p.size; }
  const out = [], walls = lines.filter(l => !l[0] && l[3] - l[2] > 1.2 * em), wall = (x0, x1, y) => walls.length < 3000 && walls.some(([, x, a, b]) => x > x0 && x < x1 && a < y && b > y);
  for (const { list } of rows) {
    list.sort((a, b) => a.x0 - b.x0); let a = null;
    for (const p of list) {
      if (a) {
        const size = Math.max(a.size, p.size), gap = (p.x0 - a.x1) / size, w = words(p);
        if (gap < -.3 && p.x0 < a.x1 - .5 * (p.x1 - p.x0) && a.c.length >= p.c.length && Math.abs(p.size - a.size) < .1 * size) { const k = a.x.findIndex(x => Math.abs(x - p.x0) < .25 * size); if (k >= 0 && a.c.slice(k, k + p.c.length).join("").replace(/\s/g, "") == w.replace(/\s/g, "")) continue; }  // drawn twice to look bold
        const t = gap < -.6 || gap > .15 && wall(a.x1 - .1 * size, p.x0 + .1 * size, p.v - .35 * size) ? null : p.script || a.script ? gap < .95 ? gap > .16 && !p.script ? " " : "" : null : between(a.c.at(-1), p.c[0], gap, a.space), mark = t == null && gap > 0 && gap < 3 && LISTED.test(words(a)) ? " " : t;
        if (mark != null) { merge(a, p, mark); a.space = p.space; if (p.size > a.size && !p.script) a.size = p.size; if (!p.script) a.script = false; continue; }
      }
      out.push(a = p);
    }
  }
  for (const p of out) if (p.c.length > 5 && /^\S(?: \S){5,}$/.test(words(p))) p.c = p.c.map(c => c.trim()), p.text = null;  // letters set far apart
  return spread(out);
}
// 日　本　銀　行: single characters at even distances are a word
function spread(ps) {
  const out = [], alone = p => p.c && p.c.length == 1 && /^[\u3040-\u30ff\u3400-\u9fff々]$/.test(p.c[0]);
  for (let i = 0; i < ps.length; i++) {
    const a = ps[i]; out.push(a); if (!alone(a)) continue; let j = i, d = 0;
    while (alone(ps[j + 1] ?? {}) && Math.abs(ps[j + 1].v - a.v) < .1 * a.size && Math.abs(ps[j + 1].size - a.size) < .1 * a.size) { const g = ps[j + 1].x0 - ps[j].x1; if (g < 0 || g > 3.4 * a.size || d && Math.abs(g - d) > .3 * a.size) break; d ||= g; j++; }
    if (j > i && !/^[日月火水木金土]+$/.test(ps.slice(i, j + 1).map(words).join(""))) { for (let k = i + 1; k <= j; k++) merge(a, ps[k], ""); i = j; }
  }
  return out;
}

// Tables with ruled lines: the lines that touch make a grid, cells without a line between them are one.
function grids(lines, em) {
  const join = (k, tol) => { const l = lines.filter(x => x[0] == k).sort((a, b) => a[1] - b[1]), out = []; for (let i = 0; i < l.length;) { let j = i; while (j < l.length && l[j][1] - l[i][1] < tol) j++; const g = l.slice(i, j).sort((a, b) => a[2] - b[2]); let c = null; for (const x of g) if (c && x[2] < c.b + 2.5) c.b = Math.max(c.b, x[3]); else out.push(c = { p: x[1], a: x[2], b: x[3] }); i = j; } return out.filter(x => x.b - x.a > em * .6); };
  const hs = join(1, 1.3), vs = join(0, 1.3); if (hs.length < 2 || !vs.length || hs.length * vs.length > 4e6) return [];
  const up = hs.concat(vs).map((_, i) => i), root = i => { while (up[i] != i) i = up[i] = up[up[i]]; return i; }; hs.forEach((h, i) => vs.forEach((v, j) => { if (h.p > v.a - 3 && h.p < v.b + 3 && v.p > h.a - 3 && v.p < h.b + 3) up[root(i)] = root(hs.length + j); }));
  const sets = new Map; hs.forEach((h, i) => { const r = root(i); (sets.get(r) ?? sets.set(r, [[], []]).get(r))[0].push(h); }); vs.forEach((v, j) => sets.get(root(hs.length + j))?.[1].push(v));
  const out = [];
  for (const [H, V] of sets.values()) {
    if (H.length < 2 || !V.length) continue; const cluster = a => { a.sort((x, y) => x - y); const c = []; for (const x of a) if (!c.length || x - c.at(-1) > 3.6) c.push(x); return c; };
    const ends = (L, O) => { const p = cluster(L.map(l => l.p)), a = Math.min(...O.map(l => l.a)), b = Math.max(...O.map(l => l.b)); if (a < p[0] - 8) p.unshift(a); if (b > p.at(-1) + 8) p.push(b); return p; }, xs = ends(V, H), ys = ends(H, V), nx = xs.length - 1, ny = ys.length - 1; if (nx < 1 || ny < 1 || nx * ny > 30000) continue;
    const id = Array.from({ length: nx * ny }, (_, i) => i), f = i => { while (id[i] != i) i = id[i] = id[id[i]]; return i; }, near = (L, p, m) => L.some(l => Math.abs(l.p - p) < 3.8 && l.a < m && l.b > m), one = (a, b) => { a = f(a); b = f(b); if (a < b) id[b] = a; else id[a] = b; };
    for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++) { if (i + 1 < nx && !near(V, xs[i + 1], (ys[j] + ys[j + 1]) / 2)) one(j * nx + i, j * nx + i + 1); if (j + 1 < ny && !near(H, ys[j + 1], (xs[i] + xs[i + 1]) / 2)) one(j * nx + i, j * nx + i + nx); }
    out.push({ x0: xs[0], x1: xs[nx], y0: ys[0], y1: ys[ny], xs, ys, nx, ny, id: id.map((_, i) => f(i)), V });
  }
  return out.sort((a, b) => (a.x1 - a.x0) * (a.y1 - a.y0) - (b.x1 - b.x0) * (b.y1 - b.y0));
}
const part = (p, a, z) => { const c = p.c.slice(a, z); c[0] = c[0].trimStart(); return { size: p.size, v: p.v, c, x: p.x.slice(a, z), e: p.e.slice(a, z), x0: p.x[a], x1: p.e[z - 1] }; };
function tables(ps, lines, em) {
  for (const t of grids(lines, em)) { if (t.x1 - t.x0 < 2.2 * em && t.y1 - t.y0 < 2.2 * em) continue;  // the frame of a sign or a box to tick
    const inside = [], rest = []; for (const p of ps) { const y = p.box != null ? (p.y0 + p.y1) / 2 : p.v - .35 * p.size, x = (p.x0 + p.x1) / 2; (y > t.y0 - 1 && y < t.y1 + 1 && (x > t.x0 - 1 && x < t.x1 + 1 || p.c && p.x0 < t.x1 - em && p.x1 > t.x0 + em) ? inside : rest).push(p); }
    if (!inside.length) continue; const cells = new Map, find1 = (a, v) => { let i = 0; while (i < a.length - 2 && v >= a[i + 1]) i++; return i; };
    const drop = p => { const y = p.box != null ? (p.y0 + p.y1) / 2 : p.v - .35 * p.size, c = t.id[find1(t.ys, y) * t.nx + find1(t.xs, (p.x0 + p.x1) / 2)]; (cells.get(c) ?? cells.set(c, []).get(c)).push(p); };
    for (let p of inside) {
      if (p.c && p.c.length > 3) for (const x of t.xs.slice(1, -1)) {  // figures of two columns that nearly touch, under a line that parts only the headings
        const k = p.x.findIndex((a, i) => i && p.c[i][0] == " " && x > p.e[i - 1] - .5 * em && x < a + .5 * em); if (k > 0 && /^[-−▲△\d.,]+$/.test(p.c.slice(0, k).join("")) && /\d/.test(p.c[k])) { drop(part(p, 0, k)); p = part(p, k, p.c.length); }
      }
      if (p.c) for (const x of t.xs.slice(1, -1).concat(p.x0 < t.x0 - em ? t.x0 : [], p.x1 > t.x1 + em ? t.x1 : [])) if (x > p.x0 + .3 * p.size && x < p.x1 - .3 * p.size && t.V.some(l => Math.abs(l.p - x) < 3.8 && l.a < p.v && l.b > p.v - .7 * p.size)) {
        const k = p.x.findIndex((a, i) => (a + p.e[i]) / 2 > x); if (k < 1) continue; const l = part(p, 0, k), r = part(p, k, p.c.length); (l.x1 < t.x0 ? q => rest.push(q) : drop)(l); p = r; if (r.x0 > t.x1) { rest.push(r); p = null; break; }
      }
      if (p) drop(p);
    }
    let text; if (cells.size == 1 || t.nx == 1) text = [...cells.entries()].sort((a, b) => a[0] - b[0]).map(c => layout(c[1], em)).join("\n");
    else {
      const rows = [], done = new Set, under = {}, end = (row, i) => { while (i < t.nx - 1 && !row[i + 1]) i++; return i; };
      for (let j = 0; j < t.ny; j++) {
        const row = Array(t.nx).fill(null); for (let i = 0; i < t.nx; i++) { const c = t.id[j * t.nx + i]; if (!done.has(c)) { done.add(c); if (cells.has(c)) row[i] = level(cells.get(c)); } }
        rows.push(row); row.forEach((c, i) => { for (const r of c ?? []) if (r.list.length > 1 && r.list.every(figure)) (under[i + "-" + end(row, i)] ??= []).push(...r.list); });
      }
      for (const k in under) under[k] = strips(under[k], 0);
      const place = (row, i, p) => {  // a cell that runs over several columns has its figures below their headings
        const z = end(row, i), s = under[i + "-" + z], x = (p.x0 + p.x1) / 2, k = s && z > i ? s.findIndex(s => x <= s.b) : -1; if (k < 0 || !figure(p)) return i; if (s.length == z - i + 1) return i + k; let j = i; while (j < z && x >= t.xs[j + 1]) j++; return j;
      };
      text = form(rows.flatMap(row => split(row, em, place)));
    }
    ps = rest.concat({ x0: t.x0, x1: t.x1, y0: t.y0, y1: t.y1, box: text, ruled: cells.size > 1 && t.nx > 1, size: em });
  }
  return ps;
}
// The lines of a set of pieces: those on one height, from left to right
function level(ps) {
  const rows = []; let r = null;
  for (const p of [...ps].sort((a, b) => (a.box != null ? (a.y0 + a.y1) / 2 : a.v - .35 * a.size) - (b.box != null ? (b.y0 + b.y1) / 2 : b.v - .35 * b.size))) {
    const y = p.box != null ? (p.y0 + p.y1) / 2 : p.v - .35 * p.size, tall = p.box != null && p.y1 - p.y0 > 2.2 * p.size;
    if (r && !tall && !r.tall && y - r.y < .5 * Math.min(p.size, r.size)) r.list.push(p); else rows.push(r = { y, size: p.size, list: [p], tall }); if (p.size > r.size) r.size = p.size;
  }
  for (const r of rows) { r.list.sort((a, b) => a.x0 - b.x0); r.x0 = r.list[0].x0; r.x1 = Math.max(...r.list.map(p => p.x1)); r.y0 = Math.min(...r.list.map(top)); r.y1 = Math.max(...r.list.map(bottom)); }
  return rows;
}
// The fine grid of a printed form is mostly empty: only its texts are worth telling, not the places between them.
const form = rows => { const wide = new Set(rows.flatMap(r => r.flatMap((c, i) => c ? [i] : []))).size, some = rows.filter(r => r.some(c => c)); return wide > 9 && some.flat().filter(c => c).length < .4 * wide * some.length ? some.map(r => r.filter(c => c).join(" | ")).join("\n") : grid(rows); };
const said = rows => rows.map(r => r.list.map(words).join(" ")).reduce(glue, "");
const figure = p => /^[\s\d０-９,，.．:：%％()（）△▲\-−－–―+*…xX×円人件日月年]+$/.test(words(p));
// One ruled row, or the several rows of figures that it holds without lines between them
function split(row, em, place) {
  const full = row.filter(c => c), many = full.filter(c => c.length > 1), on = many.reduce((a, b) => b.length > a.length ? b : a, []), ys = [];
  if (many.length > 1 && many.some(c => c.filter(r => r.list.every(figure)).length >= c.length * .6) && many.filter(c => c != on).every(c => c.filter(r => on.some(q => Math.abs(q.y - r.y) < .45 * em)).length >= c.length * .7))
    for (const y of full.flatMap(c => c.map(r => r.y)).sort((a, b) => a - b)) if (!ys.length || y - ys.at(-1) > .5 * em) ys.push(y);
  if (ys.length < 2 && !full.every(c => c.length == 1)) return [row.map(c => c ? said(c) : "")];
  return (ys.length ? ys : [-Infinity]).map((y, k) => { const line = row.map(() => []); row.forEach((c, i) => { for (const r of c ?? []) if (r.y >= y - .01 && !(r.y >= ys[k + 1] - .01)) for (const p of r.list) line[place(row, i, p)].push(words(p)); }); return line.map(l => l.join(" ")); });
}
// Where pieces stand above each other: the strips that they cover
const strips = (ps, em) => { const out = []; for (const p of ps.sort((a, b) => a.x0 - b.x0)) { const c = out.at(-1); if (c && p.x0 < c.b + .3 * em) c.b = Math.max(c.b, p.x1); else out.push({ a: p.x0, b: p.x1 }); } return out; };

// Columns: the longest strip that no line crosses, with text on both sides that is more than the cells of a table
function gutter(ps, em, lines) {
  const n = ps.length; if (n < 6 || n > 6000) return null; const by = [...ps].sort((a, b) => top(a) - top(b)), cand = new Set, wide = .85 * em, right = by.map(p => p.x1).sort((a, b) => a - b), left = by.map(p => p.x0).sort((a, b) => a - b);
  const count = new Map; for (const x of left) { const k = Math.round(x / em * 2); count.set(k, (count.get(k) ?? 0) + 1); } for (const [k, c] of count) if (c > 2) cand.add((k / 2 - .25) * em - wide / 2);
  let best = null; const xs = [...cand].filter(x => x > right[0] && x < left[n - 1]).sort((a, b) => a - b); if (xs.length > 150) return null;
  for (const x of xs) {
    const a = x - wide / 2, z = x + wide / 2; let L = [], R = [], from = -Infinity;
    const end = () => { if (L.length > 2 && R.length > 2) { const y0 = Math.max(Math.min(...L.map(top)), Math.min(...R.map(top))), y1 = Math.min(Math.max(...L.map(bottom)), Math.max(...R.map(bottom))), h = y1 - y0; if (h > 3.2 * em && (!best || h > best.h * 1.02 || h > best.h * .98 && L.length > best.L.length) && columns(L, R, em, y0, y1)) best = { x, h, L, R, y0, y1 }; } L = []; R = []; };
    for (const p of by) { if (p.x1 <= a + .01) L.push(p); else if (p.x0 >= z - .01) R.push(p); else end(); }
    end();
  }
  for (const [h, x, a, b] of lines) if (!h && b - a > 8 * em && !(best && best.h > b - a)) {  // columns that stand close to a line between them
    const near = by.filter(p => bottom(p) > a + .3 * em && top(p) < b - .3 * em), L = near.filter(p => p.x1 <= x + .3 * em), R = near.filter(p => p.x0 >= x - .3 * em); if (L.length < 3 || R.length < 3 || L.length + R.length < near.length) continue;
    const y0 = Math.max(Math.min(...L.map(top)), Math.min(...R.map(top))), y1 = Math.min(Math.max(...L.map(bottom)), Math.max(...R.map(bottom))), high = y1 - y0; if (high > 3.2 * em && !(best && best.h > high) && columns(L, R, em, y0, y1)) best = { x, h: high, L, R, y0, y1 };
  }
  return best;
}
function columns(L, R, em, y0, y1) {
  const within = s => s.filter(p => bottom(p) > y0 && top(p) < y1), l = within(L), r = within(R), plain = s => s.filter(p => p.box == null); if (l.length < 2 || r.length < 2) return false;
  if ((l.some(p => p.ruled) || r.some(p => p.ruled)) && (!plain(l).length || !plain(r).length)) return true;
  const [few, more] = l.length < r.length ? [l, r] : [r, l], level = few.filter(p => p.box == null && more.some(q => q.box == null && Math.abs(q.v - p.v) < .2 * em)).length / few.length; if (level < .35) return few.length > 3;
  // Lines at the same height on both sides: running text fills its column, the cells of a table do not.
  return [l, r].every(s => { const w = s.map(p => p.x1 - p.x0).sort((a, b) => a - b), n = s.map(p => words(p).length), most = w[w.length * .9 | 0]; return s.length > 3 && most > 10 * em && median(n) >= 11 && w.filter(x => x > .75 * most).length >= w.length * .4; });
}
// A long line that nothing crosses parts what is on its two sides, also when there is little of it.
function ruled(ps, em, lines) {
  const x0 = Math.min(...ps.map(p => p.x0)), x1 = Math.max(...ps.map(p => p.x1)), y0 = Math.min(...ps.map(top)), y1 = Math.max(...ps.map(bottom)); let best = null;
  for (const [h, q, a, b] of lines) {
    const [p0, p1, z0, z1, lo, hi] = h ? [x0, x1, y0, y1, top, bottom] : [y0, y1, x0, x1, p => p.x0, p => p.x1], long = Math.min(b, p1) - Math.max(a, p0); if (q <= z0 || q >= z1 || long < Math.max(8 * em, .75 * (p1 - p0)) || best && best.long * (best.h ? 1 : .9) >= long * (h ? 1 : .9)) continue;
    const A = [], B = []; let ok = true; for (const p of ps) { if (hi(p) <= q + .3 * em) A.push(p); else if (lo(p) >= q - .3 * em) B.push(p); else { ok = false; break; } } if (ok && A.length && B.length) best = { long, h, cut: [A, B] };
  }
  return best && Object.assign(best.cut, { h: best.h });
}
function layout(ps, em, lines = [], depth = 0, edge = 0) {
  if (!ps.length) return ""; const cut = depth < 24 && lines.length && ps.length > 1 ? ruled(ps, em, lines) : null; if (cut) return cut.map(s => layout(s, em, lines, depth + 1, cut.h ? Math.max(edge, ...ps.map(p => p.x1)) : 0)).filter(x => x).join("\n\n");
  const g = depth < 24 ? gutter(ps, em, lines) : null; if (!g) return block(ps, em, edge);
  const above = [], below = [], A = [], B = [], pitch = 2.1 * em; let y0 = g.y0, y1 = g.y1;
  for (const side of [g.L, g.R]) { const s = side.filter(p => top(p) < g.y0).sort((a, b) => bottom(b) - bottom(a)); let y = g.y0; for (const p of s) if (bottom(p) > y - pitch) y = Math.min(y, top(p)); y0 = Math.min(y0, y); const t = side.filter(p => bottom(p) > g.y1).sort((a, b) => top(a) - top(b)); y = g.y1; for (const p of t) if (top(p) < y + pitch) y = Math.max(y, bottom(p)); y1 = Math.max(y1, y); }
  const l = new Set(g.L), r = new Set(g.R); for (const p of ps) { const y = (top(p) + bottom(p)) / 2; if (l.has(p) && y >= y0 && y <= y1) A.push(p); else if (r.has(p) && y >= y0 && y <= y1) B.push(p); else (y < (y0 + y1) / 2 ? above : below).push(p); }
  if (!A.length || !B.length) return block(ps, em); return [above, A, B, below].map(s => layout(s, em, lines, depth + 1)).filter(x => x).join("\n\n");
}
// One column: lines to paragraphs, lines of several pieces to rows
function block(ps, em, edge) {  // edge: how far the lines around it go
  const rows = level(ps), out = []; let para = "", last = null, first = null; const flush = () => { if (para) out.push(para); para = ""; first = null; };
  const single = rows.filter(r => r.list.length == 1 && r.list[0].box == null), right = Math.max(...single.map(r => r.x1), single.length < 4 && edge || -Infinity), running = single.length > 5 && single.filter(r => r.x1 > right - 2 * em).length > single.length * .4, pitches = []; for (let i = 1; i < rows.length; i++) { const d = rows[i].y - rows[i - 1].y; if (d < 3 * em) pitches.push(d); } const pitch = median(pitches) || 1.5 * em;
  for (let i = 0; i < rows.length; i++) {
    const r = rows[i], gap = last ? r.y0 - last.y1 : 0, far = last && gap > Math.max(.9 * em, pitch - em * .3);
    if (r.list.length > 1 && r.list.some(p => p.box == null)) {  // several: a table without lines, when the next rows are alike
      let j = i; while (j < rows.length && (rows[j].list.length > 1 || rows[j + 1]?.list.length > 1 && rows[j].list[0].box == null && j > i) && !rows[j].tall && (j == i || rows[j].y0 - rows[j - 1].y1 < 1.6 * em)) j++;
      flush(); if (far) out.push(""); if (j - i > 1) { out.push(...loose(rows.slice(i, j), em)); i = j - 1; } else out.push(r.list.map(words).join(r.list.every(p => p.box == null) && r.list.length < 4 ? "  " : " | ")); last = rows[i]; continue;
    }
    const p = r.list[0], t = words(p); if (r.list.length > 1 || p.box != null) { flush(); if (far || p.box?.includes("\n")) out.push(""); out.push(r.list.map(words).join("\n")); if (p.box?.includes("\n")) out.push(""); last = r; continue; }
    const same = last && para && Math.abs(r.size - last.size) < .12 * r.size && !far && r.y - last.y < 2.6 * r.size, word = t.search(/[\s\u3000-\uffff]/), room = right - last?.x1 ?? 0, full = same && room < (WIDE.test(t[0]) ? 1.6 * r.size : Math.max(2 * r.size, (word < 0 ? t.length : word + 1) * .55 * r.size));
    if (full && (running || last.x1 - last.x0 > 12 * em) && !START.test(t) && last.x0 - r.x0 < 4.5 * r.size && r.x0 < (last == first && START.test(para) ? 7 : .6) * r.size + last.x0) para = glue(para, t); else { flush(); if (far) out.push(""); para = t; first = r; }
    last = r;
  }
  flush(); return out.join("\n");
}
function loose(rows, em) {
  if (rows.length > 1) {  // columns that nearly touch: wide spaces that stand above each other
    const cut = p => { if (!p.x) return [p]; const out = []; let a = 0; for (let k = 1; k < p.c.length; k++) if (p.x[k] - p.e[k - 1] > .5 * p.size && p.c[k][0] == " " && (rows.length > 2 || /^ [-\d]/.test(p.c[k]) && /[-\d]$/.test(p.c[k - 1]))) { out.push(part(p, a, k)); a = k; } return a ? [...out, part(p, a, p.c.length)] : [p]; };
    const all = rows.map(r => r.list.map(cut)), s = strips(all.flat(2), 0), at = p => s.findIndex(c => p.x0 <= c.b);
    rows = rows.map((r, i) => ({ list: r.list.flatMap((p, k) => { const out = []; if (all[i][k].length < 2) return [p]; for (const q of all[i][k]) { const l = out.at(-1); if (l && at(l) == at(q)) merge(l, q, " "); else out.push(q); } return out; }) }));
  }
  const cols = strips(rows.flatMap(r => r.list), em);
  if (cols.length > 1 && rows.every(r => new Set(r.list.map(p => cols.findIndex(c => p.x0 <= c.b))).size == r.list.length)) return grid(rows.map(r => { const c = cols.map(() => ""); for (const p of r.list) c[cols.findIndex(c => p.x0 <= c.b)] = words(p); return c; })).split("\n");
  return rows.map(r => r.list.map(p => words(p).replace(/\s*\n\s*/g, " ")).join(" | "));
}

const TURN = [(x, y) => [x, y], (x, y) => [-y, x], (x, y) => [-x, -y], (x, y) => [y, -x]], BACK = [TURN[0], (x, y) => [y, -x], TURN[2], (x, y) => [-y, x]];  // from (u, v) to the page and back
// Some programs write vertical text as single upright characters below each other.
function upright(spans) {
  const lone = s => s.c.length == 1 && cjk(s.c[0].codePointAt(0)), mid = s => (s.x[0] + s.u1) / 2, runs = []; let run = [];
  for (const s of spans[0]) { const a = run.at(-1), d = a && (s.v - a.v) / a.size; if (a && lone(s) && s.size == a.size && Math.abs(mid(s) - mid(a)) < .3 * a.size && d > .8 && d < 1.3) run.push(s); else { runs.push(run); run = lone(s) ? [s] : []; } }
  runs.push(run); const long = runs.filter(r => r.length > 2), n = long.flat().length, turn = new Set(n > .5 * spans[0].reduce((n, s) => n + s.c.length, 0) ? runs.flat() : long.flat()); if (!n) return;
  for (const r of runs) if (r.length && turn.has(r[0])) { const y = r.map(s => s.v - .88 * s.size), z = r[0].size; spans[1].push({ ...r[0], d: 1, v: .38 * z - mid(r[0]), c: r.map(s => s.c[0]), x: y, e: y.map(y => y + z), u1: y.at(-1) + z, b: y.at(-1) + z }); }
  spans[0] = spans[0].filter(s => !turn.has(s));
}
function arrange(p) {
  upright(p.spans);
  const size = p.spans.map(s => s.reduce((n, x) => n + x.c.length, 0)), main = size.indexOf(Math.max(...size.slice(0, 4))); if (!size[main] && !size[4]) return "";
  const sizes = p.spans[main].flatMap(s => Array(Math.min(50, s.c.length)).fill(s.size)), em = median(sizes) || 10;
  const lines = p.lines.map(([h, q, a, b]) => { const [x, y] = BACK[main](...(h ? [a, q] : [q, a])), [X, Y] = BACK[main](...(h ? [b, q] : [q, b])); return Math.abs(Y - y) < Math.abs(X - x) ? [1, y, Math.min(x, X), Math.max(x, X)] : [0, x, Math.min(y, Y), Math.max(y, Y)]; });
  let ps = gather(p.spans[main], em, lines);
  for (let d = 0; d < 4; d++) if (d != main && size[d]) {  // text in another direction: a box of its own
    const left = gather(p.spans[d], em), groups = []; if (left.length > 3000) continue;
    for (const s of left) { const b = { x0: s.x0 - 3 * em, x1: s.x1 + 3 * em, y0: top(s) - .6 * em, y1: bottom(s) + .6 * em, list: [s] }; for (let i = groups.length; i--;) { const g = groups[i]; if (g.x0 < b.x1 && g.x1 > b.x0 && g.y0 < b.y1 && g.y1 > b.y0) { b.x0 = Math.min(b.x0, g.x0); b.x1 = Math.max(b.x1, g.x1); b.y0 = Math.min(b.y0, g.y0); b.y1 = Math.max(b.y1, g.y1); b.list.push(...g.list); groups.splice(i, 1); } } groups.push(b); }
    for (const g of groups) {
      const x0 = Math.min(...g.list.map(s => s.x0)), x1 = Math.max(...g.list.map(s => s.x1)), y0 = Math.min(...g.list.map(top)), y1 = Math.max(...g.list.map(bottom)), a = BACK[main](...TURN[d](x0, y0)), b = BACK[main](...TURN[d](x1, y1)), text = layout(g.list, em), box = { x0: Math.min(a[0], b[0]), x1: Math.max(a[0], b[0]), y0: Math.min(a[1], b[1]), y1: Math.max(a[1], b[1]), box: text, size: em };
      if (box.x1 - box.x0 < 1.4 * em && box.y1 - box.y0 < 1.5 * em && !text.includes("\n")) { const v = (box.y0 + box.y1) / 2 + .38 * em, line = ps.filter(q => q.c && Math.abs(q.v - v) < .4 * em && q.x0 < box.x1 + em && q.x1 > box.x0 - em)[0]; if (line) { ps.push({ x0: box.x0, x1: box.x1, v: line.v, size: line.size, c: [text], x: [box.x0], e: [box.x1] }); ps.turned = true; continue; } }  // figures upright in a vertical line
      ps.push(box);
    }
  }
  if (ps.turned) ps = gather(ps.filter(q => q.c).map(q => ({ ...q, u1: q.x1, space: q.space ?? 0 })), em, lines).concat(ps.filter(q => !q.c));
  if (lines.length < 9000) ps = tables(ps, lines, em);
  const long = lines.filter(l => l[3] - l[2] > 8 * em), t = layout(ps, em, long.length < 400 ? long : []); return size[4] ? t + "\n" + p.spans[4].map(s => s.c.join("")).join(" ") : t;
}

async function pdf(b, progress) {
  let doc; try { doc = new Pdf(b); } catch (e) { if (e.message == "locked") fail("パスワードで保護されています。パスワードを外して保存し直すと読めます。"); throw e; }
  const pages = doc.pages(), fonts = new Map, out = [], bare = [], cut = []; if (!pages.length) fail("壊れています (ページが見つかりません)。");
  const oc = doc.get(doc.get(doc.root()?.OCProperties)?.D), hidden = new Set((doc.get(oc?.OFF) ?? []).filter(x => x instanceof Ref).map(x => x.n)); if (oc?.BaseState == "OFF") for (const r of doc.get(doc.get(doc.root().OCProperties).OCGs) ?? []) if (!(doc.get(oc.ON) ?? []).some(x => x.n == r.n)) hidden.add(r.n);
  let total = 0, signs = 0, lost = 0, done = 0; const until = performance.now() + 180e3;
  for (const [i, p] of pages.entries()) {
    progress(i / pages.length); await breathe(); const q = new Page(doc, p, fonts, hidden); let t = "";
    try { await q.read(p); } catch (e) { if (e instanceof Unreadable) throw e; } try { t = arrange(q); } catch { t = q.spans.flat().map(s => s.c.join("")).join("\n"); } t = t.replace(/\s*(?:[.．…‥・･·_＿]\s?){5,}\s*/g, " … ").replace(/\u00ad/g, "").trim();
    signs += q.count; lost += q.lost; done++; if (q.cut) cut.push(i + 1); if (!t && q.pictures) bare.push(i + 1); out.push(pages.length > 1 ? `[p. ${i + 1}]\n${t}` : t); if (t) total += t.length; if (total > MAX_TEXT || performance.now() > until || doc.left <= 0) break;
  }
  if (!total) fail(bare.length ? "文字が入っていません。ページがすべて画像 (スキャン) なので、読めません。" : "読める文字がありません。");
  const some = a => a.slice(0, 20).join("、") + (a.length > 20 ? " など" : ""), notes = []; if (done < pages.length) notes.push(`${pages.length}ページのうち、はじめの${done}ページだけを読みました。`); if (bare.length) notes.push(`画像だけで読めなかったページ: ${some(bare)}。`); if (cut.length) notes.push(`複雑すぎて途中までのページ: ${some(cut)}。`); if (lost > signs / 50 && lost > 20) notes.push(`文字の情報がないフォントがあり、読めない文字が${Math.round(lost / signs * 100)}%あります (�)。`);
  return { text: out.join("\n\n"), pages: pages.length, note: notes.join(" ") };
}

// Adobe-Japan1 numbers to Unicode; adobeJapan() tells what the steps mean.
const JAPAN = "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";
