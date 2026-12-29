// The small PC asked for from outside, sealed with the page's own tunnel.js as a relay would hand it on: node far.mjs PORT LINK SECRET CHAT, started by serve.py.
import { tunnel } from "../../../web/tunnel.js";
const [port, link, secret, chat] = process.argv.slice(2), plain = globalThis.fetch; globalThis.fetch = (u, o) => plain(`http://127.0.0.1:${port}${u}`, o); let bad = 0;
const ok = (c, w, x = "") => { if (!c) bad++; console.log(c ? "ok    " : "FAILED", "from outside: " + w, c ? "" : x); }, go = tunnel(/^e=([0-9a-f]{64})$/.exec(link)[1], secret), post = (p, q, more) => go(p, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(q), ...more });
const lines = async r => (await r.text()).split("\n").filter(Boolean).map(x => JSON.parse(x));

const s = await (await go("/api/status")).json(); ok(s.workshop.made && s.workshop.have && !("own" in s.workshop), "whether there is one", JSON.stringify(s.workshop));
const no = [await go("/api/workshop"), ...await Promise.all([{}, { rules: { net: "all" } }, { agent: { steps: 300 } }, { remove: true }].map(q => post("/api/workshop", q)))]; ok(no.every(r => r.status == 403) && /PCの画面だけ/.test((await no[0].json()).error), "none of its settings", no.map(r => r.status));
const r = await lines(await post("/api/run", { chat, command: "far\nout e38182\nwrite 外.txt x" })); ok(r.map(x => x.o || "").join("") == "far\nあ" && r.at(-1).done.code == 0 && r.some(x => x.file?.path == "外.txt"), "a run, without network and folders", JSON.stringify(r));
const w = `/api/chats/${chat}/work/`, name = encodeURIComponent("外.txt"); ok(await (await go(w + name)).text() == "x" && (await go(w + name, { method: "PUT", body: "漢字" })).ok && await (await go(w + name)).text() == "漢字" && (await go(w + name, { method: "DELETE" })).ok && (await go(w + name)).status == 404, "the files");
const live = await post("/api/run", { chat, command: "out 41\nread" }), from = live.body.getReader(); await from.read(); ok((await post("/api/run/input", { chat, text: "漢" })).ok && (await post("/api/run/input", { chat, end: true })).ok, "typing"); for (; !(await from.read()).done;);
const more = await post("/api/agent", { chat, go: true, minutes: 480 }), less = await post("/api/agent", { chat, go: true, minutes: 20, options: { far: false, notes: true } }); const limit = async r => /上限/.test(await r.text()); ok(await limit(more) && !await limit(less), "the agent gets no more than the settings allow", more.status + " " + less.status);
process.exit(bad ? 1 : 0);
