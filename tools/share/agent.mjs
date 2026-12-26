// Runs next to `modelkaizo serve` and connects it with worker.js. Only what the chat page needs is passed on.
// SHARE_URL: the worker's address. SHARE_AGENT_KEY: its AGENT_KEY. PORT: where the chat server listens (8080).
const url = process.env.SHARE_URL, key = process.env.SHARE_AGENT_KEY, local = `http://127.0.0.1:${process.env.PORT || 8080}`;
if (!url || !key) throw Error("SHARE_URL and SHARE_AGENT_KEY are needed");
const allowed = r => r.method == "GET" ? /^\/(index\.html|monitor|api\/status|api\/load(\/\d{1,12})?|api\/chats(\/[0-9a-z-]{1,40}(\/live)?)?)?$/.test(r.path) : r.method == "DELETE" ? /^\/api\/chats\/[0-9a-z-]{1,40}$/.test(r.path) : r.method == "POST" && /^\/api\/(send|stop)$/.test(r.path);
const pause = ms => new Promise(ok => setTimeout(ok, ms)), running = new Map();
let out = [], sending = false;

// Pieces that arrive while the last ones are on their way go together.
async function send() {
  if (sending) return; sending = true;
  while (out.length) {
    const batch = []; for (const p of out.splice(0)) { const l = batch.at(-1); if (l && l.id == p.id && !l.end) { l.data = (l.data || "") + (p.data || ""); l.end = p.end; } else batch.push(p); }
    for (let i = 0; ; i++) try {
      const r = await fetch(url + "/_agent/answer", { method: "POST", headers: { "x-agent-key": key, "content-type": "application/json" }, body: JSON.stringify(batch), signal: AbortSignal.timeout(30000) });
      if (!r.ok) throw Error("answer " + r.status);
      for (const id of await r.json()) running.get(id)?.abort(); break;
    } catch (e) { if (i == 4) { console.error(String(e)); for (const p of batch) running.get(p.id)?.abort(); break; } await pause(300 << i); }
    await pause(80);
  }
  sending = false;
}
const put = p => { out.push(p); send(); };
async function handle(r) {
  const stop = new AbortController(); running.set(r.id, stop);
  try {
    if (!allowed(r)) return put({ id: r.id, status: 404, type: "text/plain", data: "not found", end: true });
    const a = await fetch(local + r.path, { method: r.method, headers: r.body == null ? {} : { "content-type": r.type }, body: r.body ?? undefined, signal: stop.signal }), text = new TextDecoder();
    put({ id: r.id, status: a.status, type: a.headers.get("content-type") || "text/plain" });
    for await (const c of a.body) put({ id: r.id, data: text.decode(c, { stream: true }) });
    put({ id: r.id, end: true });
  } catch (e) { if (!stop.signal.aborted) put({ id: r.id, status: 502, type: "text/plain", data: "the chat server does not answer", end: true }); }
  finally { running.delete(r.id); }
}
for (let first = "?first=1", bad = 0; ;) try {
  const r = await fetch(url + "/_agent/next" + first, { headers: { "x-agent-key": key }, signal: AbortSignal.timeout(60000) });
  if (!r.ok) throw Error("next " + r.status); first = ""; for (const q of await r.json()) handle(q); if (bad) console.log("connected again"); bad = 0;
} catch (e) { if (!bad++) console.error(String(e)); await pause(Math.min(30000, 500 << Math.min(bad, 6))); }
