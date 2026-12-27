// The engine through the relay, asked with the page's own tunnel.js: node relay.mjs PORT LINK CODE FOLDER. server.py starts it beside a shared server.
// CODE: for the conversations from before. Says `restart` when it wants a new start of the engine, and goes on after a line.
import { spawn } from "node:child_process"; import { randomBytes } from "node:crypto"; import { readdirSync, readFileSync } from "node:fs"; import { createInterface } from "node:readline"; import { cloud } from "../../tools/share/cloud.mjs";
import { native, own, tunnel, x25519, hex, unhex } from "../../web/tunnel.js";
const [port, link, code] = process.argv.slice(2), KEY = "opens-the-page", AGENT = "for-the-agent", engine = /^e=([0-9a-f]{64})$/.exec(link)[1], heard = [], plain = globalThis.fetch;
let bad = 0; const ok = (c, w, x = "") => { if (!c) bad++; console.log(c ? "ok    " : "FAILED", "relay: " + w, c ? "" : String(x).replace(/[0-9a-f]{24,}/g, m => m.slice(0, 6) + "...")); }, wait = ms => new Promise(ok => setTimeout(ok, ms)), line = createInterface({ input: process.stdin })[Symbol.asyncIterator]();

// The arithmetic: published values, and the two ways a browser may have
const times = (k, p) => hex(x25519(unhex(k), unhex(p)));
ok(times("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c") == "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552" && times("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493") == "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957", "X25519 in the page: RFC 7748");
let same = true; for (let i = 0; i < 20; i++) { const a = await native.new(), b = own.new(); same &&= hex(await a.with(b.known)) == hex(await b.with(a.known)); } ok(same, "and as WebCrypto has it");

const now = { heard: x => heard.push(Buffer.from(x)) }, c = await cloud({ ACCESS_KEY: KEY, AGENT_KEY: AGENT }, now), agent = spawn(process.execPath, [new URL("../../tools/share/agent.mjs", import.meta.url).pathname.replace(/^\/(?=\w:)/, "")], { env: { ...process.env, SHARE_URL: c.site, SHARE_AGENT_KEY: AGENT, PORT: port, NODE_USE_ENV_PROXY: "" }, stdio: "ignore" });
const cookie = (await plain(`${c.site}/?key=${KEY}`, { redirect: "manual" })).headers.get("set-cookie").split(";")[0]; let meddle = null, last;
globalThis.fetch = async (u, o = {}) => { if (!u.startsWith("/")) return plain(u, o); last = [u, o]; const r = await plain(c.site + u, { ...o, headers: { ...o.headers, cookie, origin: c.site } }); return meddle ? meddle(r) : r; };
const person = () => { const secret = hex(randomBytes(32)), go = tunnel(engine, secret); return { secret, go, get: async p => (await go(p)).json(), post: (p, q) => go(p, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(q) }) }; };
for (let i = 0; i < 200; i++) { if ((await plain(c.site + "/", { headers: { cookie } })).ok) break; await wait(50); }
const a = person(), b = person(), word = "Geheimnis vom blauen Wal", name = "Kassenbuch privat.txt", inside = "漢字 grünes Krokodil";
const events = async r => (await r.text()).split("\n\n").filter(Boolean).map(x => JSON.parse(x.slice(6)));

let s = await a.get("/api/status"); ok(s.shared === true && s.own === false, "the state of the engine", JSON.stringify(s)); ok((await a.post("/api/update", { install: true })).status == 403 && !("update" in s), "nobody from outside changes the program");
const file = await (await a.post("/api/files", { name, text: inside + "\n漢字😀".repeat(3e5), size: 5 })).json(); await a.go("/api/files/" + file.id, { method: "DELETE" }); const f = await (await a.post("/api/files", { name, text: inside, size: 5 })).json();
const early = person => person.post("/api/early", { chat: "1-1", files: [f.id], text: "a", options: {} }); let part = 0; for (const t = Date.now(); part < 1 && Date.now() - t < 60e3; await wait(50)) part = (await (await early(a)).json()).done; ok(part == 1 && (await early(b)).status == 404 && (await a.get("/api/files/" + f.id)).done == 1 && (await b.go("/api/files/" + f.id)).status == 404, "a file is read before the question, for its owner only", part + " " + JSON.stringify([await a.get("/api/status"), (await a.get("/api/load")).model]));
const seen = await (await a.post("/api/files", { kind: "image", name: "Gartenzwerg.png", size: 9, width: 512, height: 512, rgb: Buffer.alloc(512 * 512 * 3, 99).toString("base64"), view: "data:image/jpeg;base64,AAAA" })).json(), parts = []; for (const t = Date.now(); Date.now() - t < 60e3 && !(parts.at(-1) >= 1);) { parts.push((await a.get("/api/files/" + seen.id)).done); await wait(20); }
ok(parts.at(-1) == 1 && parts.some(x => x > 0 && x < 1) && parts.every((x, i) => !i || x >= parts[i - 1]) && (await b.go("/api/files/" + seen.id)).status == 404 && (await b.go("/api/files/5-5")).status == 404, "how far the model is with a picture, for its owner only", parts.slice(-9).join());
await a.go("/api/files/" + seen.id, { method: "DELETE" });
const e = await events(await a.post("/api/send", { text: word, files: [f.id], options: { temperature: 0, max_tokens: 30 } })), id = e[0].id, text = e.filter(x => x.type == "text").map(x => x.delta).join(""); ok(e.at(-1).type == "done" && text, "an answer", JSON.stringify(e.at(-1)));
const chat = await a.get("/api/chats/" + id); ok(chat.messages[0].text == word && chat.messages[1].text == text && await (await a.go(`/api/chats/${id}/files/${f.id}`)).text() == inside, "is kept, with its file"); ok((await (await a.post("/api/find", { text: "blauen" })).json()).length == 1 && (await a.get("/api/load")).model, "finding, and the load"); await a.post("/api/rules", { text: "immer kurz und geheim" });
ok((await b.get("/api/chats")).length == 0 && (await b.go("/api/chats/" + id)).status == 404, "somebody else has nothing of it");
const given = (await (await a.post("/api/code", {})).json()).code, taken = await (await b.post("/api/enter", { code: given })).json(); ok(taken.secret == a.secret && (await b.post("/api/enter", { code: given })).status == 403, "a link for another device, once"); ok((await (await b.post("/api/enter", { code })).json()).adopted === 1, "the conversations from before");
const live = await a.post("/api/send", { chat: id, text: "noch einmal", options: { temperature: 0, max_tokens: 4000 } }), from = live.body.getReader(); await from.read(); await a.post("/api/stop", { chat: id }); let d; for (; !(d = await from.read()).done;); ok(true, "stopping ends the answer");
const both = async () => Promise.all([1, 2, 3].map(() => a.get("/api/chats"))); ok((await both()).every(x => x.length == 1), "several at once");

// Every address that stands in the pages and their scripts gets to the engine from outside, the way the page asks for it. A new one is found here by itself.
const web = new URL("../../web/", import.meta.url), asked = new Set(readdirSync(web).filter(n => /\.(html|js)$/.test(n)).flatMap(n => [...readFileSync(new URL(n, web), "utf8").matchAll(/(["'`])(\/[a-z][^"'`\s]*)\1/g)].map(m => m[2].replace(/\$\{[^}]*\}/g, "1-1").replace(/\?.*/, "").replace(/\/$/, "/1-1"))));
const guest = person(), reached = async r => !(r.status == 404 && await r.text() == "not found"), lost = []; for (const path of asked) {
  const ways = path.startsWith("/api/sealed") ? [() => plain(c.site + path, { method: "POST", headers: { cookie, origin: c.site }, body: "x" })] : path.startsWith("/api/") ? ["GET", "POST", "DELETE"].map(method => () => guest.go(path, { method, body: method == "POST" ? "{}" : undefined })) : [() => plain(c.site + path, { headers: { cookie } })];
  let there = false; for (const w of ways) there ||= await reached(await w()); if (!there) lost.push(path);
}
ok(["/monitor", "/changes.json", "/tunnel.js", "/documents.js", "/api/sealed", "/api/early", "/api/place", "/api/files/1-1", "/api/chats/1-1/live"].every(x => asked.has(x)) && !lost.length && !await reached(await guest.go("/api/nothing")), "all that the pages ask for gets through", [...asked].join() + " but not " + lost.join());

ok((await guest.go("/api/notes")).status == 403 && (await guest.post("/api/notes", { path: "/tmp" })).status == 403 && (await guest.post("/api/notes/save", { title: "x", text: "y" })).status == 403 && (await guest.go("/api/notes/changes")).status == 403 && (await guest.post("/api/notes/undo", { ids: ["x"] })).status == 403, "but nobody comes to the vault");

// What a dishonest relay can do
const [u, o] = last, again = await plain(c.site + u, { ...o, headers: { ...o.headers, cookie, origin: c.site } }); ok(again.status == 400, "what comes a second time is refused", again.status);
for (const path of ["/api/status", "/api/chats", "/api/enter"]) if ((await plain(`http://127.0.0.1:${port}${path}`, { headers: { "x-secret": a.secret, "x-relay": "1" } })).status != 403) ok(false, "from outside only what is sealed", path);
const changed = change => async r => { const t = await r.text(); return new Response(change(t.split("\n").slice(0, -1)).map(x => x + "\n").join(""), { status: r.status }); }, fails = async f => { meddle = f; try { const r = await a.go("/api/chats/" + id); if (!r.ok) return r.status == 421; await r.text(); return false; } catch { return true; } finally { meddle = null; } };
ok(await fails(changed(l => l.slice(0, -1))) && await fails(changed(l => [l[0], ...l.slice(2)])) && await fails(changed(l => [l[1], l[0], ...l.slice(2)])) && await fails(changed(l => [l[0], l[1], ...l.slice(1)])) && await fails(changed(l => [l[0].replace(/./, x => x == "A" ? "B" : "A"), ...l.slice(1)])) && await fails(() => new Response('{"messages":[]}')) && await fails(() => new Response("", { status: 409 })), "cut, missing, swapped, repeated, changed and made-up answers are noticed");
let first; meddle = r => { const x = r.clone(); first ??= x.text(); return r; }; await a.get("/api/chats"); const old = await first; ok(await fails(() => new Response(old)), "and one from before");
// it lets a question through, and asks the engine with only its beginning for the news that nothing was done
let done = 0; meddle = async r => { done += r.status == 200; const [u, o] = last; return plain(c.site + u, { ...o, headers: { ...o.headers, cookie, origin: c.site }, body: Buffer.from(o.body, "base64").subarray(0, 32).toString("base64") }); }; const twice = await a.post("/api/code", {}).catch(() => ({ status: 0 })); meddle = null; ok(done == 1 && twice.status == 421, "nor can it have a question done twice", done);
const wrong = tunnel(hex((await native.new()).known), a.secret); ok((await wrong("/api/chats")).status == 421, "another key in the link opens nothing");

console.log("secret " + a.secret); console.log("restart"); await line.next(); ok((await a.get("/api/chats")).length == 1 && (await a.get("/api/chats/" + id)).messages[0].text == word, "after a new start of the engine the page goes on");

// How long it takes: the same question beside the relay's way, plain and sealed, both straight to the engine
const straight = async (path, body) => { const t = performance.now(), r = await plain(`http://127.0.0.1:${port}${path}`, { method: body ? "POST" : "GET", headers: { "x-secret": a.secret, "content-type": "application/json" }, body }); await r.text(); return performance.now() - t; }, median = l => l.sort((x, y) => x - y)[l.length >> 1], relayed = globalThis.fetch;
globalThis.fetch = (u, o) => u.startsWith("/") ? plain(`http://127.0.0.1:${port}${u}`, o) : plain(u, o); const t = [[], []]; for (let i = 0; i < 40; i++) { t[0].push(await straight("/api/chats")); const t0 = performance.now(); await a.get("/api/chats"); t[1].push(performance.now() - t0); } globalThis.fetch = relayed;
const more = median(t[1]) - median(t[0]); ok(more < 20, `a question takes ${more.toFixed(1)} ms longer than an open one`);

// What passed through it: not one word, as it is, in JSON or in base64
const all = Buffer.concat(heard), ways = x => { const b = Buffer.from(x), l = [b, Buffer.from(JSON.stringify(x).slice(1, -1))]; for (let i = 0; i < 3; i++) l.push(Buffer.from(Buffer.concat([Buffer.alloc(i), b]).toString("base64").slice(i && i + 1, -4))); if (/^[0-9a-f]{64}$/.test(x)) l.push(Buffer.from(x, "hex")); return l.filter(w => w.length > 5); };
const known = [word, name, inside, text, "noch einmal", "immer kurz und geheim", "blauen", a.secret, b.secret, engine, code, given, id, f.id, seen.id, "Gartenzwerg"], found = known.filter(x => ways(x).some(w => all.includes(w))); ok(all.includes("/api/sealed") && all.length > 1e6 && !found.length, "it sees no word, no file name, no secret and no code", found.join());
agent.kill(); c.server.closeAllConnections(); c.server.close(); console.log(bad ? bad + " failed" : "all passed"); process.exit(bad ? 1 : 0);
