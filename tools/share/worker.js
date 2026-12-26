// Lets people use a chat server that runs elsewhere and only reaches the internet by outgoing HTTPS: the browser talks to this
// Cloudflare Worker, and agent.mjs next to the chat server fetches what was asked and sends the answers back.
// Nothing is stored or logged here, and what is said is sealed between the browser and the engine (web/tunnel.js). ACCESS_KEY opens the page, AGENT_KEY is for the agent.
import { DurableObject } from "cloudflare:workers";

const enc = new TextEncoder(), pause = ms => new Promise(ok => setTimeout(ok, ms)), MONTH = 30 * 86400;
async function same(a, b) {
  const [x, y] = await Promise.all([a || "", b || ""].map(s => crypto.subtle.digest("SHA-256", enc.encode(s))));
  return !!b && crypto.subtle.timingSafeEqual(x, y);
}
// What the browser keeps in place of the key: a date and its signature. A new key makes all of them worthless.
async function pass(key, until) {
  const k = await crypto.subtle.importKey("raw", enc.encode(key), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]), s = await crypto.subtle.sign("HMAC", k, enc.encode("until " + until));
  return until + "." + [...new Uint8Array(s)].map(b => b.toString(16).padStart(2, "0")).join("");
}
const cookie = async key => `mk=${await pass(key, Math.floor(Date.now() / 1000) + MONTH)}; Path=/; Max-Age=${MONTH}; HttpOnly; Secure; SameSite=Lax`;
// The body of a request, or null when it has more than `most` bytes.
async function text(req, most) {
  const d = new TextDecoder(); let s = "", n = 0; for await (const c of req.body || []) { if ((n += c.length) > most) return null; s += d.decode(c, { stream: true }); }
  return s + d.decode();
}

// Whatever a conversation brings into the page, it cannot reach any other address.
const HEAD = { "Content-Security-Policy": "default-src 'self' 'unsafe-inline' data: blob:; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'", "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Resource-Policy": "same-origin",
  "X-Content-Type-Options": "nosniff", "X-Frame-Options": "DENY", "Referrer-Policy": "no-referrer", "Cache-Control": "no-store", "X-Robots-Tag": "noindex" };
const refuse = (status, why) => Response.json({ error: why }, { status, headers: HEAD });
const page = (title, body, status) => new Response(`<!doctype html><html lang="ja"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>modelkaizo</title><link rel="icon" href="data:,">
<style>body{font:16px/1.8 system-ui,sans-serif;max-width:32em;margin:20vh auto;padding:0 20px;color:#1f2328;background:#fbfaf7}h1{font-size:20px}input,button{font:inherit;padding:6px 12px;border:1px solid #cbc7bb;border-radius:8px}@media(prefers-color-scheme:dark){body{color:#e7e6e2;background:#17191c}input,button{color:inherit;background:#212429;border-color:#444}}</style>
<h1>${title}</h1>${body}`, { status, headers: { ...HEAD, "Content-Type": "text/html; charset=utf-8" } });
// What else is in the link (e = by what the page knows the PC, code = a one-time code) stays there for the page behind it. The key can stand behind a # in the link, too: unlike ?key= that part is never sent, so neither logs nor programs that preview links get to see it.
const door = wrong => page(wrong ? "合い鍵が違います" : "合い鍵を入れてください", `<form method="post" action="/_enter"><input name="key" type="password" autocomplete="current-password" aria-label="合い鍵" required autofocus> <button>開く</button></form>
<script>(onhashchange=()=>{const h=location.hash,k=/[#&]key=([^&]+)/.exec(h),f=document.forms[0],rest=(h.match(/(?<=[#&])(e|code)=[0-9a-z]+(?=&|$)/g)||[]).join("&");f.action="/_enter"+(rest&&"#"+rest);if(k){history.replaceState(null,"","/");f.key.value=k[1];f.submit()}})()</script>`, 401);
const off = req => (req.headers.get("accept") || "").includes("text/html") ? page("いまは止まっています", '<p>モデルを動かしているPCが止まっているか、入れ替えの途中です。動き出すと、この画面は自動で開きます。</p><meta http-equiv="refresh" content="30">', 503) : refuse(503, "モデルを動かしているPCが止まっています");

export default {
  async fetch(req, env) {
    const u = new URL(req.url), key = env.ACCESS_KEY, relay = env.RELAY.get(env.RELAY.idFromName(env.BUILD || "one"));  // a new object for every worker.js: Cloudflare can keep the old one, with the old code, for as long as the agent asks it for work
    if (u.pathname.startsWith("/_agent/")) return await same(req.headers.get("x-agent-key"), env.AGENT_KEY) ? relay.fetch(req).catch(e => refuse(503, String(e))) : refuse(403, "forbidden");
    const form = u.pathname == "/_enter" && req.method == "POST", given = form ? new URLSearchParams(await text(req, 1000) || "").get("key") : u.searchParams.get("key");
    if (given && await same(given, key)) return new Response(null, { status: 303, headers: { ...HEAD, Location: u.origin + (form ? "/" : u.pathname), "Set-Cookie": await cookie(key) } });
    // Until February 2027 browsers may still hold the key itself, which they were given before there were signatures.
    const had = /(?:^|;\s*)mk=([^;]*)/.exec(req.headers.get("cookie") || "")?.[1], until = parseInt(had);
    if (form || !await same(had, key) && !(key && until > Date.now() / 1000 && await same(had, await pass(key, until)))) return door(given);
    // Other web sites may link to the page, but not ask for anything in its name.
    const from = req.headers.get("sec-fetch-site") || "none", visit = req.method == "GET" && req.headers.get("sec-fetch-mode") == "navigate";
    if (req.method != "GET" && req.headers.get("origin") != u.origin || !visit && from != "same-origin" && from != "none") return refuse(403, "forbidden");
    const r = await relay.fetch(req).catch(() => off(req)); if (!r.headers.get("content-type").startsWith("text/html")) return r;
    const p = new Response(r.body, r); p.headers.append("Set-Cookie", await cookie(key)); return p;  // whoever comes back within a month never needs the key again
  },
};

// Everything lives in memory: when Cloudflare moves or restarts this object, open answers break off, and page and agent ask again.
export class Relay extends DurableObject {
  todo = [];         // requests of the page that the agent has not confirmed yet
  open = new Map();  // number of a request -> where its answer goes
  last = 0; held = null; seen = 0; watching = false; day = 0; used = 0;  // held: ends the wait of the agent
  async fetch(req) {
    const day = Math.floor(Date.now() / 864e5), path = new URL(req.url).pathname; if (day != this.day) { this.day = day; this.used = 0; } this.used++;
    if (!path.startsWith("/_agent/")) return this.ask(req, path);
    const q = await req.json(), more = path == "/_agent/next", gone = more ? await this.next(q, req.signal) : this.take(q.pieces);
    if (more) for (const x of this.todo) { const o = this.open.get(x.id); if (o) o.taken = true; }
    return Response.json({ todo: more ? this.todo : [], gone, used: this.used });
  }
  // The agent waits here for something to do. `after`: the last request it knows of, 0 when it has just started. What it was given stays in `todo` until it asks for more, as answers can get lost.
  async next({ after, pieces }, signal) {
    if (!after) {  // what an agent before this one was working on is lost, except for what can simply be asked again
      for (const o of [...this.open.values()]) if (o.begun || o.taken && o.asked.method != "GET") this.end(o);
      this.todo = [...this.open.values()].map(o => o.asked);
    }
    const gone = this.take(pieces); this.last = Math.max(this.last, after); this.todo = this.todo.filter(q => q.id > after); this.held?.();
    if (!this.todo.length) await new Promise(ok => {
      const done = () => { if (this.held == done) this.held = null; clearTimeout(t); this.seen = Date.now(); ok(); }, t = setTimeout(done, 25000);
      this.held = done; signal?.addEventListener("abort", done);
    });
    return gone;
  }
  // Pieces of answers: {id, status, type, at, data, end, cut}. Returns the numbers of those nobody waits for any more. A piece comes twice when the agent
  // did not hear that it arrived: `at` tells how much of the answer was before it.
  take(pieces) {
    this.seen = Date.now(); const gone = [];
    for (const p of pieces) {
      const o = this.open.get(p.id); if (!o || p.at > o.at || o.out.desiredSize < 0) { gone.push(p.id); if (o) this.end(o); continue; }  // also when something is missing or the page is far too slow
      if (p.status && !o.begun) { o.begun = true; o.head(p); }
      const d = p.data.slice(o.at - p.at); if (d) { o.at += d.length; o.out.enqueue(enc.encode(d)); }
      if (p.end) this.end(o, !p.cut);
    }
    return gone;
  }
  async end(o, whole) {
    if (!this.open.delete(o.id)) return; this.todo = this.todo.filter(q => q.id != o.id || q.method != "GET" && q.path != "/api/sealed/lapse"); o.head(null);  // what somebody decided is done even if the page has left
    if (!whole) await pause(500);  // an error overtakes what has not been sent yet
    try { if (whole) o.out.close(); else o.out.error(Error("the answer broke off")); } catch {}  // the page has gone
  }
  async ask(req, path) {
    const body = req.method == "POST" ? await text(req, 1.1e7) : ""; if (body == null) return refuse(413, "文章が長すぎます");
    if (this.open.size >= 64) this.end(this.open.values().next().value);  // most likely a page that vanished without a word; a living one asks again
    const id = this.last = Math.max(this.last + 1, Date.now()), asked = { id, method: req.method, path, type: req.headers.get("content-type") || "", body }, o = { id, asked, at: 0, since: Date.now() }, head = new Promise(ok => { o.head = ok; }), leave = () => this.end(o);
    const answer = new ReadableStream({ start(c) { o.out = c; }, cancel: leave }, new ByteLengthQueuingStrategy({ highWaterMark: 16e6 })); req.signal?.addEventListener("abort", leave);
    this.open.set(id, o); this.todo.push(asked); this.held?.(); this.watch();
    const h = await head; return !h || h.status == 502 ? off(req) : new Response(answer, { status: h.status, headers: { ...HEAD, "Content-Type": h.type } });
  }
  // When the agent stays away, requests without an answer end after ten seconds and answers that have begun after a minute. The page says then that
  // it did not work, so a PC that wakes up must not do it after all.
  async watch() {
    if (this.watching) return; this.watching = true;
    for (; this.open.size; await pause(1000)) { const now = Date.now(), quiet = this.held ? 0 : now - this.seen; for (const o of [...this.open.values()]) if (o.begun ? quiet > 60000 : quiet > 10000 && now - o.since > 3000) { this.end(o); this.todo = this.todo.filter(q => q.id != o.id); } }
    this.watching = false;
  }
}
