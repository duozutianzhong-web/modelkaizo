// worker.js in an imitation of Cloudflare's runtime, for tests: one relay object behind the worker.
import { timingSafeEqual } from "node:crypto";
import { readFileSync } from "node:fs";
import http from "node:http";
import { Readable } from "node:stream";

export const listen = (s, port = 0) => new Promise(ok => s.listen(port, "127.0.0.1", () => ok(s.address().port)));
// faster: how much its clock runs ahead, so that nobody has to wait a minute. now: {object, fail(url), lose(url), heard(what)}, which may change:
// the relay object, whose request does not arrive, whose answer gets lost, and who is told all that passes in either direction.
export async function cloud(keys, now, faster = 1, name = "127.0.0.1") {
  crypto.subtle.timingSafeEqual ??= (a, b) => timingSafeEqual(Buffer.from(a), Buffer.from(b));
  const source = readFileSync(new URL("worker.js", import.meta.url), "utf8").replace(/import .* from "cloudflare:workers";/, `class DurableObject { constructor(ctx, env) { this.ctx = ctx; this.env = env; } }
const t0 = globalThis.Date.now(), Date = { now: () => t0 + (globalThis.Date.now() - t0) * ${faster} }, setTimeout = (f, ms) => globalThis.setTimeout(f, ms / ${faster});`);
  const { default: worker, Relay } = await import("data:text/javascript," + encodeURIComponent(source)), env = { ...keys, RELAY: { idFromName: n => n, get: () => ({ fetch: r => now.object.fetch(r) }) } }, heard = x => now.heard?.(x);
  const server = http.createServer(async (q, a) => {
    const stop = new AbortController(), listener = new TransformStream({ transform(d, c) { heard(d); c.enqueue(d); } }), body = ["GET", "HEAD"].includes(q.method) ? undefined : Readable.toWeb(q).pipeThrough(listener);
    a.on("close", () => { if (!a.writableFinished) stop.abort(); }); heard(`${q.method} ${q.url}\n${q.rawHeaders.join("\n")}\n`);
    try {
      if (now.fail?.(q.url)) return a.destroy();
      const r = await worker.fetch(new Request(site + q.url, { method: q.method, headers: q.headers, body, duplex: "half", signal: stop.signal }), env);
      if (now.lose?.(q.url)) return a.destroy();
      const head = [...r.headers].flat(); heard(head.join("\n") + "\n"); a.writeHead(r.status, head); if (!r.body) return a.end();
      const from = r.body.getReader(); a.on("close", () => from.cancel().catch(() => {})); for (let p; !(p = await from.read()).done;) { heard(p.value); if (!a.write(p.value)) await new Promise(ok => { a.once("drain", ok); a.once("close", ok); }); } a.end();
    } catch (e) { if (a.headersSent) a.destroy(); else { a.writeHead(500); a.end(String(e)); } }
  });
  const port = await listen(server), site = `http://${name}:${port}`; now.object = new Relay({}, env); return { site, port, worker, Relay, env, server };
}
