// node --test tools/share/test.mjs : worker.js in an imitation of Cloudflare's runtime, the real agent.mjs, and a small chat server.
import { spawn, spawnSync } from "node:child_process";
import { chmodSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import http from "node:http";
import { tmpdir } from "node:os";
import { after, beforeEach, test } from "node:test";
import assert from "node:assert/strict";
import { cloud, listen } from "./cloud.mjs";

const KEY = "the-key-of-the-page", AGENT = "the-key-of-the-agent", FASTER = 10;  // the relay's clock runs faster, so that nobody has to wait a minute
const wait = ms => new Promise(ok => setTimeout(ok, ms));
async function until(f, what) { for (let i = 0; i < 400; i++) { if (await f()) return; await wait(25); } assert.fail(what); }

// `now.lose` says whose answer gets lost on its way back, `now.fail` what does not even arrive.
let asked = []; const none = () => false, now = { fail: none, lose: none }, { site, worker, Relay, env, server } = await cloud({ ACCESS_KEY: KEY, AGENT_KEY: AGENT }, now, FASTER);
server.prependListener("request", q => asked.push(q.url));

// The chat server. A question is answered with as many numbers as it says; /live never ends by itself.
// What it is asked for lies in what is sealed, here in plain text, as the relay does not look into it.
let slow = false, seen = [], heads = [], living = 0; const hall = http.createServer(async (q, a) => {
  let body = ""; q.setEncoding("utf8"); for await (const d of q) body += d; heads.push(q.headers);
  if (q.url.startsWith("/api/sealed")) { const at = body.indexOf("\n"); [q.method, q.url] = body.slice(0, at).split(" "); body = body.slice(at + 1); } seen.push(q.method + " " + q.url);
  const say = (type, s) => { a.writeHead(200, { "content-type": type }); a.end(s); };
  if (q.url == "/") return say("text/html; charset=utf-8", "<!doctype html>会話");
  if (q.url == "/api/status") return say("application/json", '{"busy":false}');
  if (q.url == "/documents.js" && slow) { await wait(1500); return say("text/javascript", "slow"); }
  if (q.url == "/api/chats/large") return say("text/plain", "漢字😀".repeat(1e6));
  if (q.url == "/api/chats/a/live") { living++; a.on("close", () => living--); a.writeHead(200, { "content-type": "text/event-stream" }); for (let i = 0; !a.destroyed; i++) { a.write(`data: ${i}\n\n`); await wait(20); } return; }
  if (q.url == "/api/files") return say("application/json", JSON.stringify({ size: body.length, whole: JSON.parse(body).text == "漢字😀\n".repeat(6e5) }));
  if (q.url == "/api/send") { const { n, cut } = JSON.parse(body); a.writeHead(200, { "content-type": "text/event-stream" }); for (let i = 0; i < n && !a.destroyed; i++) { a.write(`data: 返事${i}\n\n`); await wait(5); } return cut ? a.destroy() : a.end(); }
  say("application/json", "{}");
});
const port = await listen(hall);

const program = readFileSync(new URL("agent.mjs", import.meta.url), "utf8").replace("300 << i", "3 << i");  // it tries again sooner, too
let agent, told = ""; const start = () => { agent = spawn(process.execPath, ["--input-type=module", "-e", program], { env: { ...process.env, SHARE_URL: site, SHARE_AGENT_KEY: AGENT, PORT: port, NODE_USE_ENV_PROXY: "" }, stdio: ["ignore", "pipe", "pipe"] }); for (const s of [agent.stdout, agent.stderr]) s.on("data", d => { told += d; }); };
const session = (await fetch(`${site}/?key=${KEY}`, { redirect: "manual" })).headers.get("set-cookie").split(";")[0];
const raw = (path, o = {}) => fetch(site + path, { redirect: "manual", ...o, headers: { cookie: session, origin: site, ...o.headers } }),
  ask = (path, o = {}) => path.startsWith("/api/") ? raw("/api/sealed" + (!o.method || path == "/api/files" ? "/lapse" : ""), { ...o, method: "POST", body: `${o.method || "GET"} ${path}\n${o.body || ""}` }) : raw(path, o), post = (path, body, o) => ask(path, { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(body), ...o });
const answer = n => Array.from({ length: n }, (_, i) => `data: 返事${i}\n\n`).join("");
beforeEach(async () => { now.lose = now.fail = none; agent?.kill(); now.object = new Relay({}, env); start(); await until(async () => (await ask("/api/status")).ok, "the agent does not come"); seen = []; heads = []; asked = []; });
after(() => { agent.kill(); server.closeAllConnections(); hall.closeAllConnections(); server.close(); hall.close(); });

test("the key opens the page and is not left anywhere", async () => {
  const closed = await fetch(site + "/"); assert.equal(closed.status, 401); assert.match(await closed.text(), /合い鍵を入れてください/);
  for (const path of ["/?key=wrong", "/api/status?key=", "/monitor?key=" + KEY + "x"]) assert.equal((await fetch(site + path)).status, 401);
  for (const path of ["/", "/monitor", "//example.com/"]) {
    const r = await fetch(`${site}${path}?key=${KEY}`, { redirect: "manual" }), c = r.headers.get("set-cookie"); assert.equal(r.status, 303); assert.equal(r.headers.get("location"), site + path);
    for (const flag of ["HttpOnly", "Secure", "SameSite=Lax", "Path=/"]) assert.ok(c.includes(flag)); assert.ok(!c.includes(KEY)); assert.equal(r.headers.get("referrer-policy"), "no-referrer"); assert.equal(r.headers.get("cache-control"), "no-store");
  }
  const enter = key => fetch(site + "/_enter", { method: "POST", body: new URLSearchParams({ key }), redirect: "manual" });
  assert.equal((await enter(KEY)).headers.get("location"), site + "/"); assert.equal((await enter("wrong")).status, 401); assert.equal((await enter(KEY + "x".repeat(2000))).status, 401);
  assert.equal((await ask("/_enter", { method: "POST", body: new URLSearchParams({ key: "wrong" }) })).status, 401);
  assert.equal(seen.length, 0);  // the PC has not been asked for any of it
});
test("cookies end, cannot be made up, and are renewed", async () => {
  const get = c => fetch(site + "/", { headers: { cookie: c } }), [, date, sign] = /=(\d+)\.(\w+)/.exec(session);
  assert.equal((await get(session)).status, 200); assert.match((await get("a=b; " + session + "; c=d")).headers.get("set-cookie"), /^mk=\d+\.\w{64};/);
  for (const c of ["mk=", "mk=wrong", `mk=${+date + 1}.${sign}`, `mk=${date}.`, `mk=${date}`, "mk=1." + sign]) assert.equal((await get(c)).status, 401, c);
  const old = await get("mk=" + KEY); assert.equal(old.status, 200); assert.ok(!old.headers.get("set-cookie").includes(KEY));
  const without = await worker.fetch(new Request(site + "/", { headers: { cookie: session } }), { ...env, ACCESS_KEY: "" }); assert.equal(without.status, 401);
  const other = await worker.fetch(new Request(site + "/", { headers: { cookie: session } }), { ...env, ACCESS_KEY: "another key" }); assert.equal(other.status, 401);
});
test("other sites can link to the page and nothing else", async () => {
  for (const origin of ["https://example.com", "null", ""]) assert.equal((await post("/api/stop", {}, { headers: { origin } })).status, 403);
  assert.equal((await ask("/api/chats/a", { method: "DELETE", headers: { origin: "https://example.com" } })).status, 403);
  for (const from of ["cross-site", "same-site"]) assert.equal((await new Promise(ok => http.get(site + "/api/status", { headers: { cookie: session, "sec-fetch-site": from, "sec-fetch-mode": "no-cors" } }, ok))).statusCode, 403);
  assert.equal((await new Promise(ok => http.get(site + "/", { headers: { cookie: session, "sec-fetch-site": "cross-site", "sec-fetch-mode": "navigate" } }, ok))).statusCode, 200);
  assert.deepEqual(seen, ["GET /"]);
});
test("only what the page needs reaches the PC", async () => {
  assert.equal((await fetch(site + "/_agent/next", { method: "POST", body: "{}" })).status, 403);
  for (const path of ["/secret", "/api/status", "/api/chats", "/api/chats/a/live", "/api/load", "/api/sealed", "/api/sealed/", "/api/sealed/lapse", "/documents.jsx", "/tunnel.js/x", "/api/update", "/api/limits", "/api/eyes", "/changes.jsonx"]) assert.equal((await raw(path)).status, 404, path);
  for (const path of ["/", "/api/send", "/api/enter", "/api/files", "/api/sealed/x", "/api/%73ealed", "/api/update", "/api/limits", "/api/eyes", "/changes.json"]) assert.equal((await raw(path, { method: "POST", body: "x" })).status, 404, path); assert.equal((await raw("/api/sealed", { method: "PUT", body: "x" })).status, 404); assert.deepEqual(seen, []);
  assert.equal((await post("/api/send", { n: 0, x: "x".repeat(1.1e7) })).status, 413);
  const chunks = new ReadableStream({ pull(c) { c.enqueue(new Uint8Array(1e6)); } }); assert.equal((await raw("/api/sealed", { method: "POST", body: chunks, duplex: "half" })).status, 413); assert.deepEqual(seen, []);
});
test("everything that the page needs reaches the PC", async () => {
  const paths = ["GET /", "GET /index.html", "GET /monitor", "GET /documents.js", "GET /tunnel.js", "GET /changes.json", "DELETE /api/chats/1-a", "GET /api/files/17-2", "POST /api/early", "GET /api/place", "POST /api/place", "POST /api/stop"];
  for (const p of paths) { const [method, path] = p.split(" "); assert.equal((method == "POST" ? await post(path, {}) : await ask(path + (path.startsWith("/api") ? "" : "?1"), { method })).status, 200, p); } assert.deepEqual(seen, paths);
  const file = await post("/api/files", { text: "漢字😀\n".repeat(6e5) }); assert.equal(file.status, 200); assert.ok((await file.json()).whole);  // 7 MB
  assert.equal((await post("/api/files", { text: "x".repeat(10.6e6) })).status, 200);  // the largest picture, sealed
});
test("nothing else is passed on", async () => {
  heads = []; const s = "0123456789abcdef".repeat(4); await ask("/api/chats", { headers: { "x-secret": s, "x-relay": "" } }); await ask("/", { headers: { "x-secret": s, "x-relay": "" } }); assert.equal(heads.length, 2);
  for (const h of heads) { assert.equal(h["x-relay"], "1"); assert.ok(!JSON.stringify(h).includes(s) && !h.cookie); }  // nobody outside can pass for somebody inside
});
test("what else is in the link outlives the key being typed", async () => {
  const html = await (await fetch(site + "/")).text(), run = new Function("location", "document", "history", "let onhashchange;" + /<script>([^]*?)<\/script>/.exec(html)[1]);
  for (const [hash, action, key] of [["#code=abc23", "/_enter#code=abc23"], ["#other", "/_enter"], ["#code=a/../b", "/_enter"], ["#key=a-_b", "/_enter", "a-_b"], ["#key=a-_b&e=0f", "/_enter#e=0f", "a-_b"], ["#code=x&e=0f&key=k", "/_enter#code=x&e=0f", "k"]]) { const f = { action: "/_enter", key: {}, submit() { this.sent = this.key.value; } }; run({ hash }, { forms: [f] }, { replaceState() {} }); assert.equal(f.action, action); assert.equal(f.sent, key); }
});
test("answers arrive whole", async () => {
  const r = await post("/api/send", { n: 300 }); assert.equal(r.headers.get("content-type"), "text/event-stream"); assert.match(r.headers.get("content-security-policy"), /default-src 'self'/); assert.equal(await r.text(), answer(300));
  assert.equal(await (await ask("/api/chats/large")).text(), "漢字😀".repeat(1e6)); assert.ok(!asked.includes("/api/stop"));
});
test("and only once when replies to the agent get lost", async () => {
  let n = 0; now.lose = path => path.startsWith("/_agent/") && ++n % 3 == 0; const all = await Promise.all([100, 200, 300].map(async n => (await post("/api/send", { n })).text()));
  assert.deepEqual(all, [100, 200, 300].map(answer)); assert.equal(seen.filter(x => x == "POST /api/send").length, 3);
});
test("an answer whose end cannot be sent breaks off", async () => {
  let n = 0; const r = await post("/api/send", { n: 40 }); now.fail = path => path == "/_agent/answer" && ++n < 25;
  assert.equal(await Promise.race([r.text().then(() => "whole", () => "cut"), wait(9000).then(() => "nothing")]), "cut"); assert.equal(now.object.open.size, 0);
});
test("several pages follow one stream, and leaving stops nothing else", async () => {
  const pages = await Promise.all([1, 2, 3].map(async () => { const stop = new AbortController(), r = await ask("/api/chats/a/live", { signal: stop.signal }); return { stop, from: r.body.getReader(), text: "" }; }));
  const read = async p => { p.text += new TextDecoder().decode((await p.from.read()).value); }; for (const p of pages) for (let i = 0; i < 3; i++) await read(p);
  assert.equal(living, 3); pages[0].stop.abort(); await until(() => living == 2, "the PC goes on for a page that has left");
  for (const p of pages.slice(1)) { for (let i = 0; i < 3; i++) await read(p); assert.ok(p.text.startsWith("data: 0\n\ndata: 1\n\ndata: 2\n\n")); p.stop.abort(); }
  await until(() => living == 0, "the PC goes on for pages that have left"); assert.deepEqual([...new Set(seen)], ["GET /api/chats/a/live"]);
  const again = new AbortController(); assert.equal((await ask("/api/chats/a/live", { signal: again.signal })).status, 200); again.abort();
});
test("very many pages", async () => {
  const stop = new AbortController(), all = []; for (let i = 0; i < 70; i++) all.push(ask("/api/chats/a/live", { signal: stop.signal })); await Promise.all(all);
  assert.ok(now.object.open.size <= 64); assert.equal((await ask("/api/status")).status, 200); stop.abort(); await until(() => living == 0, "streams stay open");
});
test("a page that does not read is given up", async () => {
  const id = 1, o = now.object; await until(() => o.held, "the agent does not wait"); const r = o.fetch(new Request(site + "/api/x")); await until(() => o.open.size, "nothing asked"); const n = o.last;
  let gone = [], at = 0; const data = "x".repeat(1e6); for (; !gone.length && at < 40e6; at += 1e6) gone = o.take([{ id: n, at, data, ...(at ? {} : { status: 200, type: "text/plain" }) }]); assert.deepEqual(gone, [n]); assert.ok(at < 20e6); await assert.rejects((await r).text());
});
test("when the PC is off the page says so, and comes back by itself", async () => {
  const cut = (await ask("/api/chats/a/live")).text().then(() => "whole", () => "cut"); agent.kill(); await wait(1200);
  const page = await ask("/", { headers: { accept: "text/html,*/*" } }), html = await page.text(); assert.equal(page.status, 503); assert.match(html, /いまは止まっています/); assert.match(html, /http-equiv="refresh"/);
  const api = await ask("/api/status"); assert.equal(api.status, 503); assert.ok((await api.json()).error); assert.equal(await cut, "cut");
  start(); await until(async () => (await ask("/")).ok, "it does not come back");
});
test("a PC that wakes up does nothing that the page has given up", { skip: process.platform == "win32" }, async () => {
  await until(() => now.object.held, "the agent does not wait"); agent.kill("SIGSTOP");
  await ask("/api/status"); const all = [post("/api/send", { n: 3 }), post("/api/stop", {}), ask("/api/chats/a", { method: "DELETE" })]; for (const r of all) assert.equal((await r).status, 503);
  const stop = new AbortController(), left = post("/api/send", { n: 3 }, { signal: stop.signal }).catch(() => {}); await until(() => now.object.open.size, "nothing asked"); const file = post("/api/files", { text: "x" }, { signal: stop.signal }).catch(() => {}); await until(() => now.object.open.size == 2, "nothing asked"); stop.abort(); await left; await file;  // nobody told this page anything
  agent.kill("SIGCONT"); await until(async () => (await ask("/api/status")).ok, "it does not come back"); await wait(300); assert.deepEqual(seen.filter(x => x != "GET /api/status"), ["POST /api/send"]);
});
test("a new agent takes over what can be asked again", async () => {
  slow = true; const again = ask("/documents.js"), send = post("/api/send", { n: 1e4 }); assert.equal((await send).status, 200); await until(() => seen.length == 2, "not asked"); agent.kill(); start();
  assert.equal(await (await again).text(), "slow"); slow = false; await assert.rejects((await send).text()); assert.equal(seen.filter(x => x == "POST /api/send").length, 1);
});
test("a new relay object goes on with the same agent", async () => {
  now.object = new Relay({}, env); await until(async () => (await ask("/api/status")).ok, "the agent does not come back"); assert.equal(await (await post("/api/send", { n: 20 })).text(), answer(20));
});
test("an answer that breaks off on the PC breaks off in the page", async () => {
  const r = await post("/api/send", { n: 5, cut: true }), d = new TextDecoder(); let s = ""; await assert.rejects(async () => { for await (const c of r.body) s += d.decode(c, { stream: true }); }); assert.ok(answer(5).startsWith(s));
  hall.closeAllConnections(); await new Promise(ok => hall.close(ok)); const none = await ask("/", { headers: { accept: "text/html" } }); assert.equal(none.status, 503); assert.match(await none.text(), /いまは止まっています/); await listen(hall, port);
});
test("what it costs", async () => {
  for (let i = 0; i < 20; i++) { assert.equal((await ask("/api/status")).status, 200); await wait(30); } assert.ok(asked.length < 60, `${asked.length} requests for 20 questions`);
  const stream = async () => { asked = []; const t = Date.now(); await (await post("/api/send", { n: 600 })).text(); return [asked.length, (Date.now() - t) / 1000]; };
  let [n, s] = await stream(); assert.ok(n < 10 * s + 8, `${n} requests for an answer of ${s} seconds`); now.object.used = 9e4; [n, s] = await stream(); assert.ok(n < s + 5, `${n} requests for ${s} seconds when the day's are running out`);
});
test("deploy.sh shows its token to curl and to no other program", { skip: process.platform == "win32" }, () => {
  const d = mkdtempSync(tmpdir() + "/mk-"), said = f => readFileSync(d + "/" + f, "utf8");
  writeFileSync(d + "/curl", `#!/bin/bash
echo "$@" >> "${d}/args"; while [ $# -gt 0 ]; do [ "$1" != -K ] || cat "$2" >> "${d}/config"; shift; done; echo '{"success": true, "result": {"subdomain": "x"}}'
`); chmodSync(d + "/curl", 0o755);
  const r = spawnSync("bash", [new URL("deploy.sh", import.meta.url).pathname], { env: { ...process.env, PATH: d + ":" + process.env.PATH, SHARE_KEYS: d + "/keys", CLOUDFLARE_ACCOUNT_ID: "a", CLOUDFLARE_API_TOKEN: "t-o-k-e-n" }, encoding: "utf8" });
  try { assert.ok(said("args").includes("api.cloudflare.com")); assert.ok(!said("args").includes("t-o-k-e-n")); assert.ok(said("config").includes('header = "Authorization: Bearer t-o-k-e-n"'), r.stderr); } finally { rmSync(d, { recursive: true }); }
});
