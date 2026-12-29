// The virtual PC as the page sees it, scripted, for mock.js: WORKSHOP=ready, new (not made yet), fails (the first making breaks off), ask (the AI asks each time).
// Nothing is run: words in the code choose what happens. What it answers is written down in engine/WORKSHOP.md, "What the page expects".
const sleep = t => new Promise(r => setTimeout(r, t)), zlib = require('zlib');
const crc = b => { let c = ~0; for (const x of b) { c ^= x; for (let i = 0; i < 8; i++) c = c >>> 1 ^ (c & 1 && 0xedb88320); } return ~c >>> 0; };
const png = (w, h, f) => {  // a real picture: a curve
  const raw = Buffer.alloc((3 * w + 1) * h, 255), part = (t, d) => { const b = Buffer.concat([Buffer.from(t), d]), r = Buffer.alloc(b.length + 8); r.writeUInt32BE(d.length); b.copy(r, 4); r.writeUInt32BE(crc(b), b.length + 4); return r; }, head = Buffer.alloc(13);
  for (let y = 0; y < h; y++) { raw[y * (3 * w + 1)] = 0; for (let x = 0; x < w; x++) if (Math.abs(f(x / w) * h - y) < 2.5 || x < 2 || y > h - 3) raw.set([20, 110, 170], y * (3 * w + 1) + 1 + 3 * x); }
  head.writeUInt32BE(w); head.writeUInt32BE(h, 4); head.set([8, 2, 0, 0, 0], 8); return Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'), part('IHDR', head), part('IDAT', zlib.deflateSync(raw)), part('IEND', Buffer.alloc(0))]);
};
exports.workshop = kind => {
  if (!kind) return null; const MB = 1e6, PARTS = [['cpp', 'C++', 'g++ でC++のプログラムを作って動かします。', 190], ['node', 'Node.js', 'JavaScriptのプログラムを動かします。', 62], ['science', '計算とグラフ', 'Pythonの numpy と matplotlib。', 140], ['git', 'git', '変更の記録を扱います。', 18]], asked = [], runs = new Map(), work = new Map(), waits = new Map(), always = new Set(); let made = kind != 'new' && kind != 'fails', fails = kind == 'fails', have = [], job = null, why = '';
  const rules = { use: kind == 'ask' ? 'ask' : 'free', net: 'none', hosts: [], folder: 'none', at: '', memory: 256, seconds: 60 }, agents = { start: 'show', tools: { pc: true, web: true, notes: true, write: false }, minutes: 30, rounds: 40 }, works = new Map();
  const short = own => ({ made, have, ...own && { own: true, ...job && { job }, ...why && { why } } }), told = () => { const parts = PARTS.map(([id, title, about, size]) => ({ id, title, about, bytes: size * MB, there: have.includes(id) })); return { is: job ? 'making' : why ? 'broken' : made ? 'ready' : 'none', what: job?.now || why, done: job?.done || 0, disk: made ? 96 * MB + parts.reduce((n, x) => n + (x.there ? x.bytes : 0), 0) : 0, parts, rules, agent: agents }; };
  const does = async (id, end) => { const mine = job = { id, done: 0, now: '仮想PCを用意しています' }; why = ''; for (const [d, now] of [[.12, '部品をダウンロードしています。'], [.43, '部品をダウンロードしています。'], [.8, '組み立てています。']]) { await sleep(700); if (job != mine) return; Object.assign(mine, { done: d, now }); if (fails && d > .4) { fails = false; job = null; why = 'ダウンロードが途中で切れました。もう一度お試しください。'; return; } } await sleep(700); if (job != mine) return; job = null; end(); };
  const files = id => work.get(id) || work.set(id, new Map()).get(id), keep = (chat, path, data) => { files(chat).set(path, data); return { path, size: data.length }; };
  const curve = () => png(480, 300, x => .5 - .4 * Math.sin(6.3 * x));
  // What a program does, by what stands in it: tells o, e and files, and gives the end
  const play = async (code, chat, tell, run) => {
    const t = Date.now(), end = o => ({ code: 0, seconds: Math.max(.4, (Date.now() - t) / 1000), ...o }), typed = async () => { while (!run.stop && !run.typed.length && !run.ended) await sleep(30); return run.typed.shift(); };
    if (/import numpy|matplotlib/.test(code) && !have.includes('science')) { tell({ e: 'Traceback (most recent call last):\n  File "/work/main.py", line 1, in <module>\n    import numpy as np\nModuleNotFoundError: No module named \'numpy\'\n' }); return end({ code: 1 }); }
    if (/savefig/.test(code)) { tell({ o: '\x1b[32m描いています\x1b[0m\n' }); await sleep(200); for (let i = 0; i <= 100; i += 20) { tell({ o: `\r${i}%` }); await sleep(40); } tell({ o: '\n' }); tell({ file: keep(chat, 'graph.png', curve()) }); tell({ file: keep(chat, '結果/表.csv', Buffer.from('x,y\n1,2\n')) }); return end(); }
    if (/input\(|cin/.test(code)) { tell({ o: '名前は？ ' }); const n = await typed(); if (run.stop) return end({ code: 137, stopped: true }); if (n == null) { tell({ e: 'EOFError: EOF when reading a line\n' }); return end({ code: 1 }); } tell({ o: `こんにちは、${n.trim()}さん\n` }); return end(); }
    if (/while True|for\(;;\)/.test(code)) { for (let i = 1; !run.stop && Date.now() - t < 1000 * run.seconds; i++) { tell({ o: `${i}回目\n` }); await sleep(60); } return run.stop ? end({ code: 137, stopped: true }) : end({ code: 137, late: true, seconds: run.seconds }); }
    if (/たくさん/.test(code)) { for (let i = 0; i < 40; i++) { tell({ o: (`${i} ` + 'あいうえお'.repeat(20) + '\n').repeat(200) }); await sleep(5); } tell({ o: 'おしまい\n' }); return end(); }
    if (/1 *\/ *0|items\[5\]/.test(code)) { tell({ o: '計算します\n' }); await sleep(150); tell({ e: 'Traceback (most recent call last):\n  File "/work/main.py", line 4, in <module>\n    print(items[5])\n          ~~~~~^^^\nIndexError: list index out of range <img src=x onerror="window.bad=1">\n' }); return end({ code: 1 }); }
    await sleep(120); tell({ o: '1 3 5 7 9\n' }); await sleep(120); tell({ o: 'おわり\n' }); return end();
  };
  return {
    status: short, asked, set(o) { if (o.seconds) rules.seconds = o.seconds; if (o.have) have = o.have; if (o.agent) Object.assign(agents, o.agent); },
    // Answers one of its addresses, or nothing
    async handle(q, r, u, m, { j, no, own }) {
      if (u == '/api/workshop') {
        if (!own) return no(403, '仮想PCの設定を変えられるのは、modelkaizoを動かしているPCの画面だけです。'), true; if (m) asked.push(m);
        if (m?.rules) { const x = { ...rules, ...m.rules }; if (x.folder != 'none' && (!x.at || /ない/.test(x.at))) return no(400, 'PCのフォルダが見つかりません: ' + x.at), true; Object.assign(rules, m.rules); } if (m?.agent) Object.assign(agents, m.agent); if (m?.make) does('base', () => made = true); if (m?.add) does(m.add, () => have = [...have, m.add]); if (m?.reset) does('reset', () => have = []); if (m?.remove) { made = false; have = []; }
        await sleep(40); return j(told()), true;
      }
      if (u == '/api/run/input') { const x = runs.get(m.run); if (!x) return no(404, 'このプログラムは、もう終わっています。'), true; asked.push(m); if (m.end) x.ended = true; else x.typed.push(m.text); return j({}), true; }
      if (u == '/api/run/stop') { const x = runs.get(m.run); if (x) x.stop = true; return j({}), true; }
      if (u == '/api/run/allow') { asked.push(m); if (m.always) always.add(m.chat); if (!m.id) return always.delete(m.chat), j({}), true; const f = waits.get(m.id); if (!f) return no(404, 'no such question'), true; f(!!m.yes); return j({}), true; }
      if (u == '/api/agent') { asked.push(m); const w = works.get(m.chat); if (!w) return no(404, 'この会話で、いま動いているエージェントはありません。'), true; if (m.do == 'pause') w.pause = true; else w.said.push(m.text); return j({}), true; }
      if (u == '/api/run') {
        asked.push(m); if (!made) return no(409, '仮想PCがまだ用意されていません。'), true; if (/満杯/.test(m.files?.[0]?.text)) return no(400, 'ファイルが大きすぎます。'), true;
        const x = { typed: [], stop: false, seconds: rules.seconds }; runs.set(m.run, x); r.writeHead(200, { 'content-type': 'application/x-ndjson' }); r.on('close', () => { x.stop = true; }); const tell = o => r.write(JSON.stringify(o) + '\n');
        tell({ step: 'starting' }); await sleep(150); tell({ step: 'running' }); const code = m.files?.map(f => f.text).join('\n') || m.command; if (/切れる/.test(code)) { tell({ o: 'はじめ\n' }); await sleep(100); return q.socket.destroy(), true; }
        const d = await play(code, m.chat, tell, x); runs.delete(m.run); tell({ done: d }); r.end(); return true;
      }
      const w = u.match(/^\/api\/chats\/([^/]+)\/work\/?(.*)$/); if (!w) return false; const l = files(w[1]), path = decodeURIComponent(w[2]);
      if (!path) return j({ files: [...l].map(([path, d]) => ({ path, size: d.length })) }), true; if (!l.has(path)) return no(404, 'このファイルはもうありません。'), true; r.writeHead(200, { 'content-type': 'application/octet-stream' }); r.end(l.get(path)); return true;
    },
    // The steps of an answer: コード = wrong at first, then right; グラフ = a picture; the text of the answer after them
    async steps(text, chat, a, tell, over) {
      if (!/コード|グラフ/.test(text) || rules.use == 'never') return; const run = []; let n = 0;
      const step = async (tool, r, code) => {
        if (tool == 'run_code' && rules.use == 'ask' && !always.has(chat)) { const id = 'q' + ++n, files = run.filter(x => x.tool == 'write_file').map(x => x.path); tell({ type: 'ask', id, tool, files, text: r.text }); const yes = await new Promise(ok => { waits.set(id, ok); const t = setInterval(() => { if (over()) { clearInterval(t); ok(false); } }, 50); }); waits.delete(id); tell({ type: 'asked', id, yes }); if (!yes) return; }
        const x = { tool, ...r, out: '', err: '' }, k = run.push(x), made = []; a.steps = [{ run }]; tell({ type: 'run', n: k, tool, ...r }); if (!code) { const o = { code: 0, seconds: 0, made: [r.path], gone: [] }; Object.assign(x, o); return tell({ type: 'outcome', n: k, ...o }); }
        const d = await play(r.text, chat, o => { if (o.file) return made.push(o.file.path); x[o.e ? 'err' : 'out'] += o.e || o.o; tell({ type: 'ran', n: k, delta: o.e || o.o, error: !!o.e }); }, { typed: [], stop: false, seconds: 60 }), o = { code: 0, late: false, stopped: false, cut: false, why: '', ...d, made, gone: [] }; Object.assign(x, o); tell({ type: 'outcome', n: k, ...o });
      }, one = text => step('run_code', { language: 'python', path: '', text }, true);
      if (/グラフ/.test(text)) { have = ['science']; return one('import matplotlib.pyplot as plt\nplt.plot([1, 2, 3])\nplt.savefig("graph.png")\n'); }
      await step('write_file', { path: 'main.py', text: 'items = [5, 3, 9, 1, 7]\nprint(items[5])\n' }); await sleep(200); await one('items = [5, 3, 9, 1, 7]\n\n# <b>一番大きいもの</b>\nprint(items[5])\n'); if (over()) return; await sleep(300); await one('items = [5, 3, 9, 1, 7]\nprint(*sorted(items))\nprint("おわり")\n');
    },
    // The agent: a plan of three steps, the work on them, a look at it, the report. It can go on from wherever it stood; むずかしい = the second step fails
    async agent(chat, text, old, tell, over, push) {
      const g = old?.agent || { state: 'plan', plan: [], log: [], rounds: 0, seconds: 0 }, w = works.get(chat) || { said: [] }, last = g.state, copy = x => JSON.parse(JSON.stringify(x)), now = () => g.plan.findIndex(s => s.state == 'now') + 1; w.pause = false; works.set(chat, w); have = [...new Set([...have, 'science'])]; let n = 0, more = 0;
      const phase = p => { g.state = p; tell({ type: 'phase', phase: p, round: g.rounds, rounds: agents.rounds, seconds: g.seconds, limit: 60 * agents.minutes }); }, plan = () => tell({ type: 'plan', steps: copy(g.plan) }), set = (i, state, result = '') => { Object.assign(g.plan[i], { state, result }); plan(); };
      const heard = () => { for (const t of w.said.splice(0)) { tell({ type: 'steered', text: t }); g.plan.push({ text: t, state: 'open', result: '' }); plan(); } }, turn = async p => { await sleep(300); if (over()) throw 'stopped'; if (w.pause) throw 'paused'; if (g.rounds >= agents.rounds + more) throw 'limit'; g.rounds++; g.seconds += 7; heard(); phase(p); }, log = o => { const x = { step: now(), ...o }; g.log.push(x); return x; }, say = async t => { log({ say: t }); for (const x of t.match(/.{1,4}/gs)) { tell({ type: 'say', delta: x }); await sleep(8); } };
      const run = async (tool, r) => { const x = { tool, language: '', path: '', ...r, out: '', err: '', made: [], gone: [] }, k = n++; log({ run: x }); tell({ type: 'run', n: k, tool, ...r }); if (tool == 'write_file') { keep(chat, r.path, Buffer.from(r.text)); Object.assign(x, { code: 0, seconds: 0, made: [r.path] }); } else Object.assign(x, await play(r.text, chat, o => { if (o.file) return x.made.push(o.file.path); x[o.e ? 'err' : 'out'] += o.e || o.o; tell({ type: 'ran', n: k, delta: o.e || o.o, error: !!o.e }); }, { typed: [], stop: false, seconds: 60 })); const { out, err, text, ...o } = x; tell({ type: 'outcome', n: k, ...o }); };
      const python = text => run('run_code', { language: 'python', text }), done = (state, text = '') => { g.state = state; push({ role: 'assistant', text, agent: copy(g), ...state != 'done' && { more: true }, ...state == 'stopped' && { stopped: true }, tokens: 80, seconds: 6 }); return { type: 'done', agent: state, ...state != 'done' && { more: true }, stopped: state == 'stopped', tokens: 80, seconds: 6, read_tokens: 60, read_seconds: 1, used: 1200, total: 1200, ram: 4.95e9 }; };
      const work = [async () => { await say('まず、練習用のデータを書きます。'); await run('write_file', { path: '売上.csv', text: '月,売上\n1,120\n2,90\n3,150\n' }); await turn('work'); tell({ type: 'search', goal: '売上のまとめ方', queries: ['売上 月別'] }); log({ search: '売上のまとめ方' }); return 'データを売上.csvに書きました。'; },
        async () => { await say('合計を計算します。'); await python('items = [120, 90, 150]\nprint(items[5])\n'); await turn('work'); if (/むずかしい/.test(text)) return null; await say('番号がずれていました。直します。'); await python('items = [120, 90, 150]\nprint(sum(items))\n'); await turn('work'); return '合計は360でした。'; }, async () => { await python('import matplotlib.pyplot as plt\nplt.savefig("graph.png")\n'); return 'graph.pngに描きました。'; }];
      try {
        if (old) { if (last == 'limit') more = g.rounds; plan(); for (const x of g.log) { const step = x.step; if (x.say) tell({ type: 'say', delta: x.say, step }); if (x.search) tell({ type: 'say', delta: '', step }); if (x.run) { const { out, err, ...r } = x.run; tell({ type: 'run', ...x.run, n, step }); tell({ type: 'outcome', ...r, n: n++ }); } } }
        if (!g.plan.length) { phase('plan'); await turn('plan'); g.plan = ['売上のデータを作る', '月ごとの合計を<b>計算</b>する', 'グラフを描く'].map(text => ({ text, state: 'open', result: '' })); plan(); if (agents.start == 'show') return done('ask'); }
        heard(); for (let i; (i = g.plan.findIndex(s => /open|now/.test(s.state))) >= 0;) { set(i, 'now'); await turn('work'); const r = work[i] ? await work[i]() : 'しました。'; set(i, r ? 'done' : 'failed', r || '数がそろわず、計算できませんでした。'); }
        await turn('check'); await python('print("確かめ")\n'); await turn('report'); const report = '売上をまとめて、グラフにしました。\n\n- 合計: **360**\n'; let t = ''; for (const x of report.match(/[^]{1,3}/g)) { t += x; tell({ type: 'text', delta: x }); await sleep(8); } return done('done', t);
      } catch (e) { if (typeof e != 'string') throw e; return done(e); }
    },
    says: text => /グラフ/.test(text) ? 'グラフを描きました。' : /部品/.test(text) ? '部品だけの答えです。\n\n```python\nprint(1 / 0)\n```\n' : /コード|見本/.test(text) ? SAMPLES : '',
  };
};
const block = (l, s) => '```' + l + '\n' + s + '\n```\n\n', SAMPLES = '小さい順に並べるプログラムです。\n\n' + block('python', 'items = [5, 3, 9, 1, 7]\nprint(*sorted(items))\nprint("おわり")') + 'まちがいのあるもの:\n\n' + block('py', 'items = [5, 3]\nprint("計算します")\n\nprint(items[5])') + '名前をきくもの:\n\n' + block('python', 'name = input("名前は？ ")\nprint(f"こんにちは、{name}さん")') +
  '止まらないもの:\n\n' + block('js', 'for(;;) console.log(++i + "回目")') + 'グラフ:\n\n' + block('python', 'import matplotlib.pyplot as plt\nplt.savefig("graph.png")') + 'C++とC:\n\n' + block('c++', '#include <iostream>\nint main() { std::cout << "a"; }') + block('c', '#include <stdio.h>\nint main() { puts("a"); }') + 'シェル:\n\n' + block('bash', 'echo たくさん') +
  'ページ:\n\n' + block('html', '<!doctype html>\n<html><head><title>時計</title><style>body{font:20px sans-serif;color:#0a5}</style></head>\n<body><h1 id="t">…</h1><button onclick="t.textContent=\'押した\'">押す</button>\n<script>t.textContent = "動いた"; try { parent.document.title = "のぞいた" } catch { t.dataset.kept = 1 }</script></body></html>') + 'そのほか:\n\n' + block('json', '{"a": 1}') + '以上です。\n';
