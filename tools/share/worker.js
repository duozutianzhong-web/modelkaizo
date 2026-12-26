// Lets one person use a chat server that runs elsewhere and only reaches the internet by outgoing HTTPS: the browser talks to this
// Cloudflare Worker, and agent.mjs next to the chat server fetches what was asked and sends the answers back.
// Nothing is stored here. ACCESS_KEY opens the page, AGENT_KEY is for the agent.
import { DurableObject } from "cloudflare:workers";

const enc = new TextEncoder();
async function same(a, b) {
  const [x, y] = await Promise.all([a || "", b].map(s => crypto.subtle.digest("SHA-256", enc.encode(s))));
  return !!b && crypto.subtle.timingSafeEqual(x, y);
}
const HEAD = { "X-Content-Type-Options": "nosniff", "X-Frame-Options": "DENY", "Referrer-Policy": "no-referrer", "Cache-Control": "no-store", "X-Robots-Tag": "noindex" };
const page = (title, body, status) => new Response(`<!doctype html><html lang="ja"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>modelkaizo</title>
<style>body{font:16px/1.8 system-ui,sans-serif;max-width:32em;margin:20vh auto;padding:0 20px;color:#1f2328;background:#fbfaf7}h1{font-size:20px}input,button{font:inherit;padding:6px 12px;border:1px solid #cbc7bb;border-radius:8px}@media(prefers-color-scheme:dark){body{color:#e7e6e2;background:#17191c}input,button{color:inherit;background:#212429;border-color:#444}}</style>
<h1>${title}</h1>${body}`, { status, headers: { ...HEAD, "Content-Type": "text/html; charset=utf-8", "Content-Security-Policy": "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'" } });
const enter = key => new Response(null, { status: 303, headers: { ...HEAD, Location: "/", "Set-Cookie": `mk=${key}; Path=/; Max-Age=2592000; HttpOnly; Secure; SameSite=Lax` } });

export default {
  async fetch(req, env) {
    const u = new URL(req.url), relay = env.RELAY.get(env.RELAY.idFromName("one"));
    if (u.pathname.startsWith("/_agent/")) return await same(req.headers.get("x-agent-key"), env.AGENT_KEY) ? relay.fetch(req) : new Response("forbidden", { status: 403 });
    const given = u.pathname == "/_enter" && req.method == "POST" ? (await req.formData()).get("key") : u.searchParams.get("key");
    if (given && await same(given, env.ACCESS_KEY)) return enter(given);
    const cookie = /(?:^|;\s*)mk=([^;]*)/.exec(req.headers.get("cookie") || "")?.[1];
    if (!await same(cookie, env.ACCESS_KEY)) return page("合い鍵を入れてください", '<form method="post" action="/_enter"><input name="key" type="password" autocomplete="current-password" aria-label="合い鍵" autofocus> <button>開く</button></form>', 401);
    const origin = req.headers.get("origin");
    if (req.method != "GET" && origin != u.origin) return new Response("forbidden", { status: 403 });
    if (+(req.headers.get("content-length") || 0) > 4e6) return new Response("too large", { status: 413 });
    return relay.fetch(req);
  },
};

export class Relay extends DurableObject {
  queue = []; open = new Map(); wake = null; seen = 0;
  agent(path, req) { return path == "/_agent/next" ? this.next(req) : this.answer(req); }
  // The agent waits here for something to do.
  async next(req) {
    if (new URL(req.url).searchParams.has("first")) { for (const o of this.open.values()) o.end(); this.open.clear(); this.queue = []; }
    this.seen = Date.now(); this.wake?.();
    if (!this.queue.length) await new Promise(ok => { const t = setTimeout(ok, 25000); this.wake = () => { clearTimeout(t); ok(); }; });
    this.seen = Date.now(); return Response.json(this.queue.splice(0));
  }
  // [{id, status, type, data, end}]: pieces of answers. Returns the numbers of those nobody listens to any more.
  async answer(req) {
    this.seen = Date.now(); const gone = [];
    for (const p of await req.json()) { const o = this.open.get(p.id); if (!o || o.closed) { gone.push(p.id); this.open.delete(p.id); continue; } if (p.status) o.head(p); if (p.data) o.write(p.data); if (p.end) { o.end(); this.open.delete(p.id); } }
    return Response.json(gone);
  }
  async fetch(req) {
    const u = new URL(req.url); if (u.pathname.startsWith("/_agent/")) return this.agent(u.pathname, req);
    const off = () => u.pathname == "/" || u.pathname == "/monitor" ? page("いまは止まっています", "<p>開発用のサーバーが動いていません。しばらくしてから開き直してください。</p>", 503) : Response.json({ error: "開発用のサーバーが止まっています" }, { status: 503, headers: HEAD });
    if (Date.now() - this.seen > 60000) return off();
    const id = crypto.randomUUID(), { readable, writable } = new TransformStream(undefined, { highWaterMark: 1e6 }), w = writable.getWriter();
    const o = { closed: false, write: d => { w.write(enc.encode(d)).catch(() => { o.closed = true; }); }, end: () => { w.close().catch(() => {}); o.head({ status: 502, type: "text/plain" }); } };
    w.closed.catch(() => { o.closed = true; });
    const head = new Promise(ok => { o.head = ok; setTimeout(() => ok(null), 45000); }); this.open.set(id, o);
    this.queue.push({ id, method: req.method, path: u.pathname, type: req.headers.get("content-type") || "", body: req.method == "POST" ? await req.text() : null }); this.wake?.();
    const h = await head; if (!h) { this.open.delete(id); return off(); }
    return new Response(readable, { status: h.status, headers: { ...HEAD, "Content-Type": h.type } });
  }
}
