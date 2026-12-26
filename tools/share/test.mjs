// node --test tools/share/test.mjs : worker.js in an imitation of Cloudflare's runtime, the real agent.mjs, and a small chat server.
import { spawn, spawnSync } from "node:child_process";
import { timingSafeEqual } from "node:crypto";
import { chmodSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import http from "node:http";
import { tmpdir } from "node:os";
import { Readable } from "node:stream";
import { after, beforeEach, test } from "node:test";
import assert from "node:assert/strict";

const KEY = "the-key-of-the-page", AGENT = "the-key-of-the-agent", FASTER = 10;  // the relay's clock runs faster, so that nobody has to wait a minute
crypto.subtle.timingSafeEqual ??= (a, b) => timingSafeEqual(Buffer.from(a), Buffer.from(b));
const source = readFileSync(new URL("worker.js", import.meta.url), "utf8").replace(/import .* from "cloudflare:workers";/, `class DurableObject { constructor(ctx, env) { this.ctx = ctx; this.env = env; } }
const t0 = globalThis.Date.now(), Date = { now: () => t0 + (globalThis.Date.now() - t0) * ${FASTER} }, setTimeout = (f, ms) => globalThis.setTimeout(f, ms / ${FASTER});`);
const { default: worker, Relay } = await import("data:text/javascript," + encodeURIComponent(source));
const wait = ms => new Promise(ok => setTimeout(ok, ms)), listen = (s, port = 0) => new Promise(ok => s.listen(port, "127.0.0.1", () => ok(s.address().port)));
async function until(f, what) { for (let i = 0; i < 400; i++) { if (await f()) return; await wait(25); } assert.fail(what); }

// Cloudflare: one relay object behind the worker. `lose` says whose answer gets lost on its way back, `fail` what does not even arrive.
let object, asked = [], lose = () => false, fail = lose; const env = { ACCESS_KEY: KEY, AGENT_KEY: AGENT, RELAY: { idFromName: n => n, get: () => ({ fetch: r => object.fetch(r) }) } };
const cloud = http.createServer(async (q, a) => {
  const stop = new AbortController(), body = ["GET", "HEAD"].includes(q.method) ? undefined : Readable.toWeb(q);
  a.on("close", () => { if (!a.writableFinished) stop.abort(); }); asked.push(q.url);
  try {
    if (fail(q.url)) return a.destroy();
    const r = await worker.fetch(new Request(site + q.url, { method: q.method, headers: q.headers, body, duplex: "half", signal: stop.signal }), env);
    if (lose(q.url)) return a.destroy();
    a.writeHead(r.status, [...r.headers].flat()); if (!r.body) return a.end();
    const from = r.body.getReader(); a.on("close", () => from.cancel().catch(() => {})); for (let p; !(p = await from.read()).done;) if (!a.write(p.value)) await new Promise(ok => { a.once("drain", ok); a.once("close", ok); }); a.end();
  } catch (e) { if (a.headersSent) a.destroy(); else { a.writeHead(500); a.end(String(e)); } }
});
const site = "http://127.0.0.1:" + await listen(cloud);

// The chat server. A question is answered with as many numbers as it says; /live never ends by itself.
let seen = [], heads = [], living = 0; const hall = http.createServer(async (q, a) => {
  let body = ""; q.setEncoding("utf8"); for await (const d of q) body += d; seen.push(q.method + " " + q.url); heads.push(q.headers);
  const say = (type, s) => { a.writeHead(200, { "content-type": type }); a.end(s); };
  if (q.url == "/") return say("text/html; charset=utf-8", "<!doctype html>会話");
  if (q.url == "/api/status") return say("application/json", '{"busy":false}');
  if (q.url == "/api/chats/slow") { await wait(1500); return say("application/json", '"slow"'); }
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
const ask = (path, o = {}) => fetch(site + path, { redirect: "manual", ...o, headers: { cookie: session, origin: site, ...o.headers } }), post = (path, body, o) => ask(path, { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(body), ...o });
const answer = n => Array.from({ length: n }, (_, i) => `data: 返事${i}\n\n`).join("");
beforeEach(async () => { lose = fail = () => false; agent?.kill(); object = new Relay({}, env); start(); await until(async () => (await ask("/api/status")).ok, "the agent does not come"); seen = []; heads = []; asked = []; });
after(() => { agent.kill(); cloud.closeAllConnections(); hall.closeAllConnections(); cloud.close(); hall.close(); });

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
  for (const path of ["/secret", "/api/chats/a/b", "/api/chats/%2e%2e%2fx", "/api/chats/a/files/", "/api/chats/a/files/../../b/files", "/api/chats//files/1", "/api/chats/a/files/.rules", "/api/files/1", "/documents.jsx", "/api/send"]) assert.equal((await ask(path)).status, 404);
  for (const path of ["/api/chats", "/api/chats/a/live", "/api/files/1", "/api/status"]) assert.equal((await post(path, {})).status, 404); assert.equal((await ask("/api/send", { method: "PUT", body: "x" })).status, 404); assert.deepEqual(seen, []);
  assert.equal((await post("/api/send", { n: 0, x: "x".repeat(8e6) })).status, 413);
  const chunks = new ReadableStream({ pull(c) { c.enqueue(new Uint8Array(1e6)); } }); assert.equal((await ask("/api/send", { method: "POST", body: chunks, duplex: "half" })).status, 413); assert.deepEqual(seen, []);
});
test("everything that the page needs reaches the PC", async () => {
  const paths = ["GET /", "GET /index.html", "GET /monitor", "GET /documents.js", "GET /api/status", "GET /api/load", "GET /api/load/12", "GET /api/rules", "GET /api/chats", "GET /api/chats/1-a", "GET /api/chats/1-a/files/17-2",
    "DELETE /api/chats/1-a", "DELETE /api/files/17-2", "POST /api/stop", "POST /api/answer-now", "POST /api/find", "POST /api/enter", "POST /api/code", "POST /api/rules", "POST /api/chats/1-a"];
  for (const p of paths) { const [method, path] = p.split(" "); assert.equal((method == "POST" ? await post(path, {}) : await ask(path + "?1", { method })).status, 200, p); } assert.deepEqual(seen, paths);
  const file = await post("/api/files", { text: "漢字😀\n".repeat(6e5) }); assert.equal(file.status, 200); assert.ok((await file.json()).whole);  // 7 MB
});
test("the secret of a person reaches the PC with everything asked, and stays nowhere", async () => {
  const mine = "0123456789abcdef".repeat(4), yours = "fedcba9876543210".repeat(4), words = [], was = {}; for (const k of ["log", "info", "warn", "error", "debug"]) { was[k] = console[k]; console[k] = (...a) => words.push(a.join(" ")); }
  try {
    await Promise.all([mine, yours].flatMap(s => [ask("/api/chats/1-a", { headers: { "x-secret": s } }), post("/api/stop", {}, { headers: { "content-type": "application/json", "x-secret": s } }), ask("/api/files/17-2", { method: "DELETE", headers: { "x-secret": s } })]));
    assert.equal(heads.length, 6); for (const s of [mine, yours]) assert.equal(heads.filter(h => h["x-secret"] == s).length, 3); heads = [];
    for (const s of ["", "x", mine + "0", mine.toUpperCase(), mine.slice(1) + " "]) await ask("/api/chats", { headers: { "x-secret": s } }); await ask("/api/chats"); assert.equal(heads.length, 6); assert.ok(heads.every(h => !("x-secret" in h) && h["x-relay"] == "1"));  // none is better than half of one
    await ask("/", { headers: { "x-relay": "" } }); assert.equal(heads.at(-1)["x-relay"], "1");  // nobody outside can pass for somebody inside
    let n = 0; const r = await post("/api/send", { n: 40 }, { headers: { "content-type": "application/json", "x-secret": mine } }); fail = path => path == "/_agent/answer" && ++n < 25; const cut = await r.text().then(() => "whole", () => "cut"); assert.equal(cut, "cut"); fail = () => false;
  } finally { Object.assign(console, was); }
  await until(() => told.includes("/_agent/answer") || told.includes("fetch failed"), "the agent says nothing of what failed"); assert.ok(!told.includes(mine) && !told.includes(yours)); assert.ok(!words.join().includes(mine)); assert.ok(!asked.join().includes(mine)); assert.ok(![...object.open.values(), ...object.todo].some(o => JSON.stringify(o).includes(mine)));
});
test("a code in the link outlives the key being typed", async () => {
  const html = await (await fetch(site + "/")).text(), run = new Function("location", "document", "history", "let onhashchange;" + /<script>([^]*?)<\/script>/.exec(html)[1]);
  for (const [hash, action] of [["#code=abc23", "/_enter#code=abc23"], ["#other", "/_enter"], ["#code=a/../b", "/_enter"]]) { const f = { action: "/_enter", key: {}, submit() {} }; run({ hash }, { forms: [f] }, { replaceState() {} }); assert.equal(f.action, action); }
});
test("answers arrive whole", async () => {
  const r = await post("/api/send", { n: 300 }); assert.equal(r.headers.get("content-type"), "text/event-stream"); assert.match(r.headers.get("content-security-policy"), /default-src 'self'/); assert.equal(await r.text(), answer(300));
  assert.equal(await (await ask("/api/chats/large")).text(), "漢字😀".repeat(1e6)); assert.ok(!asked.includes("/api/stop"));
});
test("and only once when replies to the agent get lost", async () => {
  let n = 0; lose = path => path.startsWith("/_agent/") && ++n % 3 == 0; const all = await Promise.all([100, 200, 300].map(async n => (await post("/api/send", { n })).text()));
  assert.deepEqual(all, [100, 200, 300].map(answer)); assert.equal(seen.filter(x => x == "POST /api/send").length, 3);
});
test("an answer whose end cannot be sent breaks off", async () => {
  let n = 0; const r = await post("/api/send", { n: 40 }); fail = path => path == "/_agent/answer" && ++n < 25;
  assert.equal(await Promise.race([r.text().then(() => "whole", () => "cut"), wait(9000).then(() => "nothing")]), "cut"); assert.equal(object.open.size, 0);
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
  assert.ok(object.open.size <= 64); assert.equal((await ask("/api/status")).status, 200); stop.abort(); await until(() => living == 0, "streams stay open");
});
test("a page that does not read is given up", async () => {
  const id = 1, o = object; await until(() => o.held, "the agent does not wait"); const r = o.fetch(new Request(site + "/api/x")); await until(() => o.open.size, "nothing asked"); const n = o.last;
  let gone = [], at = 0; const data = "x".repeat(1e6); for (; !gone.length && at < 40e6; at += 1e6) gone = o.take([{ id: n, at, data, ...(at ? {} : { status: 200, type: "text/plain" }) }]); assert.deepEqual(gone, [n]); assert.ok(at < 20e6); await assert.rejects((await r).text());
});
test("when the PC is off the page says so, and comes back by itself", async () => {
  const cut = (await ask("/api/chats/a/live")).text().then(() => "whole", () => "cut"); agent.kill(); await wait(1200);
  const page = await ask("/", { headers: { accept: "text/html,*/*" } }), html = await page.text(); assert.equal(page.status, 503); assert.match(html, /いまは止まっています/); assert.match(html, /http-equiv="refresh"/);
  const api = await ask("/api/status"); assert.equal(api.status, 503); assert.ok((await api.json()).error); assert.equal(await cut, "cut");
  start(); await until(async () => (await ask("/")).ok, "it does not come back");
});
test("a PC that wakes up does nothing that the page has given up", { skip: process.platform == "win32" }, async () => {
  await until(() => object.held, "the agent does not wait"); agent.kill("SIGSTOP");
  await ask("/api/status"); const all = [post("/api/send", { n: 3 }), post("/api/stop", {}), ask("/api/chats/a", { method: "DELETE" })]; for (const r of all) assert.equal((await r).status, 503);
  const stop = new AbortController(), left = post("/api/send", { n: 3 }, { signal: stop.signal }).catch(() => {}); await until(() => object.open.size, "nothing asked"); const file = post("/api/files", { text: "x" }, { signal: stop.signal }).catch(() => {}); await until(() => object.open.size == 2, "nothing asked"); stop.abort(); await left; await file;  // nobody told this page anything
  agent.kill("SIGCONT"); await until(async () => (await ask("/api/status")).ok, "it does not come back"); await wait(300); assert.deepEqual(seen.filter(x => x != "GET /api/status"), ["POST /api/send"]);
});
test("a new agent takes over what can be asked again", async () => {
  const slow = ask("/api/chats/slow"), send = post("/api/send", { n: 1e4 }); assert.equal((await send).status, 200); await until(() => seen.length == 2, "not asked"); agent.kill(); start();
  assert.equal(await (await slow).text(), '"slow"'); await assert.rejects((await send).text()); assert.equal(seen.filter(x => x == "POST /api/send").length, 1);
});
test("a new relay object goes on with the same agent", async () => {
  object = new Relay({}, env); await until(async () => (await ask("/api/status")).ok, "the agent does not come back"); assert.equal(await (await post("/api/send", { n: 20 })).text(), answer(20));
});
test("an answer that breaks off on the PC breaks off in the page", async () => {
  const r = await post("/api/send", { n: 5, cut: true }), d = new TextDecoder(); let s = ""; await assert.rejects(async () => { for await (const c of r.body) s += d.decode(c, { stream: true }); }); assert.ok(answer(5).startsWith(s));
  hall.closeAllConnections(); await new Promise(ok => hall.close(ok)); const none = await ask("/", { headers: { accept: "text/html" } }); assert.equal(none.status, 503); assert.match(await none.text(), /いまは止まっています/); await listen(hall, port);
});
test("what it costs", async () => {
  for (let i = 0; i < 20; i++) { assert.equal((await ask("/api/status")).status, 200); await wait(30); } assert.ok(asked.length < 60, `${asked.length} requests for 20 questions`);
  const stream = async () => { asked = []; const t = Date.now(); await (await post("/api/send", { n: 600 })).text(); return [asked.length, (Date.now() - t) / 1000]; };
  let [n, s] = await stream(); assert.ok(n < 10 * s + 8, `${n} requests for an answer of ${s} seconds`); object.used = 9e4; [n, s] = await stream(); assert.ok(n < s + 5, `${n} requests for ${s} seconds when the day's are running out`);
});
test("deploy.sh shows its token to curl and to no other program", { skip: process.platform == "win32" }, () => {
  const d = mkdtempSync(tmpdir() + "/mk-"), said = f => readFileSync(d + "/" + f, "utf8");
  writeFileSync(d + "/curl", `#!/bin/bash
echo "$@" >> "${d}/args"; while [ $# -gt 0 ]; do [ "$1" != -K ] || cat "$2" >> "${d}/config"; shift; done; echo '{"success": true, "result": {"subdomain": "x"}}'
`); chmodSync(d + "/curl", 0o755);
  const r = spawnSync("bash", [new URL("deploy.sh", import.meta.url).pathname], { env: { ...process.env, PATH: d + ":" + process.env.PATH, SHARE_KEYS: d + "/keys", CLOUDFLARE_ACCOUNT_ID: "a", CLOUDFLARE_API_TOKEN: "t-o-k-e-n" }, encoding: "utf8" });
  try { assert.ok(said("args").includes("api.cloudflare.com")); assert.ok(!said("args").includes("t-o-k-e-n")); assert.ok(said("config").includes('header = "Authorization: Bearer t-o-k-e-n"'), r.stderr); } finally { rmSync(d, { recursive: true }); }
});
