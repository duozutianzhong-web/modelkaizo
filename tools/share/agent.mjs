// Runs next to `modelkaizo serve` and connects it with worker.js. Only what the chat page needs is passed on.
// The chat server has to know that a request comes from outside (x-relay); it needs --shared, so that nobody is at home there.
// SHARE_URL: the worker's address. SHARE_AGENT_KEY: its AGENT_KEY. PORT: where the chat server listens (8080).
const url = process.env.SHARE_URL, key = process.env.SHARE_AGENT_KEY, local = `http://127.0.0.1:${process.env.PORT || 8080}`;
if (!url || !key) throw Error("SHARE_URL and SHARE_AGENT_KEY are needed");
const allowed = r => r.method == "GET" ? /^\/(index\.html|monitor|documents\.js|api\/(status|rules)|api\/load(\/\d{1,12})?|api\/chats(\/[0-9a-z-]{1,40}(\/live|\/files\/[0-9-]{1,40})?)?)?$/.test(r.path) : r.method == "DELETE" ? /^\/api\/(chats|files)\/[0-9a-z-]{1,40}$/.test(r.path) : r.method == "POST" && /^\/api\/(send|stop|answer-now|files|rules|find|enter|code|chats\/[0-9a-z-]{1,40})$/.test(r.path);
const pause = ms => new Promise(ok => setTimeout(ok, ms)), running = new Map();
const PER_DAY = 1e5;  // requests that Cloudflare's free plan allows in a day
const out = new Map();  // number of a request -> the piece of its answer that has not been sent yet
let used = 0, together = false, sending = false;

async function post(path, body, ms) {
  const r = await fetch(url + path, { method: "POST", headers: { "x-agent-key": key, "content-type": "application/json" }, body: JSON.stringify(body), signal: AbortSignal.timeout(ms) });
  if (!r.ok) throw Error(`${path} ${r.status} ${(await r.text()).slice(0, 200)}`);
  const a = await r.json(); used = a.used; for (const id of a.gone) running.get(id)?.abort(); return a;
}
const gathered = () => { const p = [...out.values()]; out.clear(); return p; };
// Pieces that arrive while others are on their way go together. The more of the day's requests are used up, the longer they gather, so that these last until midnight (UTC).
async function send() {
  if (sending) return; sending = true;
  while (out.size) {
    const pieces = gathered();
    for (let i = 0; ; i++) try { await post("/_agent/answer", { pieces }, 30000); break; }
    catch (e) {
      if (i < 8) { await pause(Math.min(10000, 300 << i)); continue; }
      console.error(String(e)); for (const { id, at } of pieces) { out.set(id, { id, at, data: "", end: true, cut: true }); running.get(id)?.abort(); } break;  // the page has to hear that the rest is missing
    }
    await pause(Math.min(3000, 100 * 2 ** (5 * used / PER_DAY)));
  }
  sending = false;
}
async function handle(r) {
  const stop = new AbortController(); let at = 0, begun = false; running.set(r.id, stop);
  const say = (data, more) => { const l = out.get(r.id); if (l) { l.data += data; Object.assign(l, more); } else out.set(r.id, { id: r.id, at, data, ...more }); at += data.length; if (!together) send(); };
  const refuse = (status, why) => say(why, { status, type: "text/plain", end: true });
  try {
    if (!allowed(r)) return refuse(404, "not found");
    const a = await fetch(local + r.path, { method: r.method, headers: { "x-relay": "1", ...(r.secret && { "x-secret": r.secret }), ...(r.method == "POST" && { "content-type": r.type }) }, body: r.method == "POST" ? r.body : undefined, redirect: "manual", signal: stop.signal }), text = new TextDecoder();
    begun = true; say("", { status: a.status, type: a.headers.get("content-type") || "text/plain" });
    for await (const c of a.body || []) say(text.decode(c, { stream: true }));
    say("", { end: true });
  } catch { if (begun) say("", { end: true, cut: true }); else refuse(502, "the chat server does not answer"); }
  finally { running.delete(r.id); }
}
// Answers that are complete at once go along with the question for more work: one request instead of two.
for (let after = 0, pieces = [], bad = 0; ;) try {
  const { todo } = await post("/_agent/next", { after, pieces }, 40000); pieces = []; if (bad) console.log("connected again"); bad = 0; if (todo.length) after = todo.at(-1).id;
  together = true; await Promise.race([Promise.all(todo.map(handle)), pause(150)]); together = false;
  if (!sending && [...out.values()].every(p => p.end)) pieces = gathered(); else send();
} catch (e) { if (!bad++) console.error(String(e)); await pause(Math.min(15000, 250 * 2 ** bad)); }
