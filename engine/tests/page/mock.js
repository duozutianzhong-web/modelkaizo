// A scripted engine for the page: node mock.js PAGE [PORT] prints the port it listens on. Words in the question choose what happens
// (検索 or 首相, 失敗, ノート = looks into the notes, エラー, 長文 = a long question, 長い = a long answer, 短く, 忘れ, 思い出); POST /test makes the network worse.
// The conversations belong to who comes first with a secret; others have none. Codes: own, old, passed (each once).
// Environment: SHARED = no secret of its own, UPDATE = a release with a newer one ("fails": which does not run), PACE = how many times faster, EMPTY = no conversations yet, NOSEARCH, THINKING = none|switch|levels, WORKSHOP: see workshop.js.
const http = require('http'), fs = require('fs'); let stop = false, n = 0; const [, , page, port] = process.argv; const FAST = +process.env.PACE || 1, shop = require('./workshop.js').workshop(process.env.WORKSHOP);
const sleep = t => new Promise(r => setTimeout(r, t / FAST));
const src = [{ n: 1, title: '内閣総理大臣 高市 早苗 | 首相官邸', url: 'https://www.kantei.go.jp/jp/105/meibo/daijin/takaichi_sanae.html' }, { n: 2, title: '<img src=x onerror=alert(1)> 歴代内閣総理大臣の一覧とその在任期間、内閣の構成についての詳しい解説', url: 'https://ja.wikipedia.org/wiki/x', date: '2026-02-18' }, { n: 3, title: 'BoJ raises its policy rate to around 1.5% by 7-2 vote', url: 'https://www.tokyobrief.com/a', date: '2026-12-20' }, { n: 4, title: 'https://daily-drops.com/articles/mt-fuji-climbing-fee-very-long-address', url: 'https://daily-drops.com/articles/x' }];
const cited = '現在の首相は **高市早苗** さんです [1][2]。\n\n- 就任日: 2026年2月18日 [1, 2]\n- 第105代 [1]\n- 不明な番号 [9]、配列 `a[1]`、[リンク](https://example.com/)\n\n日本銀行は12月18日に政策金利を1.5%へ引き上げました [3]。\n';
const noted = [{ n: 1, title: '歯医者の予約と、次に行くときに先生に聞いておきたいこと', url: 'obsidian://open?vault=%E7%A7%81%E3%81%AE%E3%83%8E%E3%83%BC%E3%83%88&file=%E5%81%A5%E5%BA%B7%2F%E6%AD%AF%E5%8C%BB%E8%80%85', date: '2026-12-20', note: '健康/歯医者.md' }, { n: 2, title: '2026-12-26', url: 'obsidian://open?vault=%E7%A7%81%E3%81%AE%E3%83%8E%E3%83%BC%E3%83%88&file=2026-12-26', date: '2026-12-26', note: '2026-12-26.md' }, { n: 5, title: 'bad', url: 'obsidian://advanced-uri?x', note: 'x.md' }];
const longText = `# クイックソートの仕組みと実装

クイックソートは、**基準の値(ピボット)**を1つ選び、それより小さい組と大きい組に分けることを繰り返して並べ替える方法です。平均の計算量は \`O(n log n)\` で、追加の記憶領域がほとんど要りません。

## 手順

1. 配列から基準の値を1つ選ぶ
2. 基準より小さい値を左、大きい値を右に集める
   - 等しい値はどちらに入れてもよい
   - 真ん中に集めると、同じ値が多いときに速い
3. 左右それぞれに同じことを繰り返す

## C++での実装

\`\`\`cpp
#include <algorithm>
#include <iostream>
#include <vector>

// 範囲 [first, last) を並べ替える。長い行がどう表示されるかを確かめるために、このコメントはわざと横に長く書いてあります。0123456789 0123456789
template <class T> void quick_sort(std::vector<T>& v, int first, int last) {
    if (last - first < 2) return;
    const T pivot = v[first + (last - first) / 2];
    int i = first, j = last - 1;
    while (i <= j) {
        while (v[i] < pivot) i++;
        while (pivot < v[j]) j--;
        if (i <= j) std::swap(v[i++], v[j--]);
    }
    quick_sort(v, first, j + 1);
    quick_sort(v, i, last);
}

int main() {
    std::vector<int> v{5, 3, 9, 1, 7};
    quick_sort(v, 0, (int)v.size());
    for (int x : v) std::cout << x << ' ';
}
\`\`\`

## ほかの方法との比較

| 方法 | 平均 | 最悪 | 追加の記憶 | 安定 | 向いている場面 |
|---|---|---|---|---|---|
| クイックソート | O(n log n) | O(n²) | O(log n) | いいえ | ふつうの配列 |
| マージソート | O(n log n) | O(n log n) | O(n) | はい | 順序を保ちたいとき |
| ヒープソート | O(n log n) | O(n log n) | O(1) | いいえ | 記憶が限られるとき |

> 実際の開発では、まず標準ライブラリの \`std::sort\` を使ってください。自分で書くより速く、間違いもありません。

---

### まとめ

- 平均では速いが、**選び方が悪いと遅くなる**ことがある
- *安定ではない*ので、同じ値の順序は保たれない
`;
const now = Date.now(), day = 864e5, chats = {}; const titles = ['クイックソートをC++で書いて', '取引先へのお礼メール', '東京の消費税率は今何パーセント？ 国会で減税の議論はどうなっている？', '夏の思い出をテーマに詩を書いて', 'Pythonで家計簿', '光合成の仕組みを小学生に説明して', '退職の挨拶メールの例文', 'What is the current policy interest rate of the Bank of Japan?', '桃太郎のあらすじ', 'SQLで重複行を消す方法', '札幌市の人口', '猫の名前を10個考えて', '来月の旅行の計画', '読書感想文の書き方'];
const msgs = q => [{ role: 'user', text: q }, { role: 'assistant', think: '', text: cited, sources: src, searches: ['現在の首相 (首相 2026 / 内閣)'], tokens: 160, seconds: 12 }];
if (!process.env.EMPTY) titles.forEach((t, i) => { const id = '100-' + i; chats[id] = { id, title: t, updated: now - [0.01, 0.02, 0.1, 1, 1.2, 3, 4, 5, 12, 20, 31, 45, 80, 300][i] * day, messages: msgs(t) }; });
const many = []; for (let i = 0; i < 100; i++) many.push({ role: 'user', text: `質問${i + 1}: 並べ替えについて教えて` }, { role: 'assistant', think: i % 5 ? '' : '少し考える。', text: longText, tokens: 700, seconds: 50 }); if (!process.env.EMPTY) chats['200-1'] = { id: '200-1', title: 'とても長い会話', updated: now - 2 * day, messages: many };

// The same rules as the engine's: one answer after the other, on their own; anyone can listen from the beginning.
let current = null; const waiting = [];
class Job {
  constructor(id, at, added, m) { Object.assign(this, { id, at, added, m, t: Date.now(), pieces: [], now: null, over: false, ears: new Set() }); }
  tell(e, last) { if (this.over) return; if (/^(waiting|reading|speed)$/.test(e.type)) this.now = e; else { if (this.now && this.now.type != 'speed') this.now = null; const p = this.pieces.at(-1); if (/^(text|think)$/.test(e.type) && p?.type == e.type) this.pieces[this.pieces.length - 1] = { type: e.type, delta: p.delta + e.delta }; else this.pieces.push(e); } for (const r of this.ears) put(r, e); if (last) { this.over = true; for (const r of this.ears) r.end(); } }
  follow(r) { r.writeHead(200, { 'content-type': 'text/event-stream' }); put(r, { type: 'chat', id: this.id, at: this.at, seconds: (Date.now() - this.t) / 1000 }); for (const e of [...this.pieces, ...this.now ? [this.now] : []]) put(r, e); if (this.over) return r.end(); this.ears.add(r); r.on('close', () => this.ears.delete(r)); }
}
const put = (r, e) => r.write('data: ' + JSON.stringify(e) + '\n\n'), find = id => current?.id == id && !current.over ? current : waiting.find(j => j.id == id), lineUp = () => waiting.forEach((j, i) => { if (i || current) j.tell({ type: 'waiting', before: i + (current ? 1 : 0), preparing: false }); });
async function next() { if (current || !waiting.length) return; current = waiting.shift(); stop = false; lineUp(); const j = current; j.t = Date.now(); j.tell({ type: 'begins' }); const last = await write(j); current = null; j.tell(last, true); next(); }
async function write(j) {
  const c = chats[j.id], m = j.m, e = o => j.tell(o), text = c.messages[j.at].text, old = m.more && c.messages[j.at + 1]; c.messages.length = j.at + 1; if (shop && m.options.agent) return shop.agent(j.id, text, old, e, () => stop, x => chats[j.id] && c.messages.push(x)); const a = { role: 'assistant', think: '', text: old?.text || '', tokens: 0, seconds: 0 }; if (old) e({ type: 'text', delta: old.text }); let used = 900;
  const say = async (k, s, pace) => { for (const w of s.slice(a[k].length).match(/[\s\S]{1,3}/g)) { if (stop || breaks) { a.stopped = true; return; } a[k] += w; a.tokens++; e({ type: k == 'think' ? 'think' : 'text', delta: w }); if (a.tokens % 8 == 0) e({ type: 'speed', tokens: a.tokens, seconds: a.tokens / 13.4, used, total: used + (text.includes('忘れ') ? 250000 : 0) }); await sleep(pace); } };
  if (text.includes('思い出')) { a.recalled = ['(前の会話) 旅行は京都に行きたいと話した。', '(前の会話) 予算は5万円。']; e({ type: 'recalled', texts: a.recalled }); }
  if (text.includes('長文')) for (let i = 1; i < 10 && !stop; i++) { e({ type: 'reading', done: i * 2048, total: 20480 }); await sleep(350); }
  if (text.includes('エラー') && !shop) { await sleep(400); return { type: 'error', message: 'SSDに空きがありません' }; }
  if (!m.options.search || !/首相|検索|失敗|混雑/.test(text)) await sleep(500);
  if (m.options.search && /首相|検索|失敗|混雑/.test(text)) {
    e({ type: 'search', goal: '2026年12月26日現在の日本の首相', queries: ['首相 2026', '内閣'] }); await sleep(900); a.searches = ['2026年12月26日現在の日本の首相 (首相 2026 / 内閣)'];
    if (/混雑/.test(text)) for (let i = 2; i >= 0; i--) { e({ type: 'search_waits', seconds: i }); await sleep(i ? 1000 : 400); }
    if (/失敗/.test(text)) e({ type: 'search_failed', message: '検索サービスにつながりませんでした(curl 6)' }); else { e({ type: 'sources', sources: src.slice(0, 2) }); await sleep(500); e({ type: 'search', goal: '政策金利', page: src[2].url }); a.searches.push(`政策金利 (${src[2].url})`); await sleep(500); e({ type: 'sources', sources: src.slice(2) }); a.sources = src; } await sleep(900);
  }
  if (m.options.notes && /ノート/.test(text)) { e({ type: 'search', notes: true, goal: '歯医者の予約の日', queries: ['歯医者 予約'] }); await sleep(900); a.searches = ['ノート: 歯医者の予約の日 (歯医者 予約)']; a.sources = noted; e({ type: 'sources', sources: noted }); if (!c.notes) { c.notes = 'read'; e({ type: 'guard' }); } await sleep(500); }
  if (m.options.notes && /足して/.test(text)) { a.changes = [change('c1', 'append', '買い物.md', '- 卵', '- 卵\n- 牛乳 <img src=x onerror="window.bad=1">'), { action: 'delete', file: '旅行.md', state: 'refused' }]; a.changes.slice(0, 1).forEach(x => e({ type: 'change', change: x })); edits.unshift(a.changes[0]); c.kept = [change('c2', 'task', '仕事/予定.md', '- [ ] 電話', '- [x] 電話')]; edits.unshift(c.kept[0]); await sleep(300); }
  if (shop) await shop.steps(text, j.id, a, e, () => stop);
  if (m.options.effort != 'off') await say('think', '質問は並べ替えについて。まず仕組みを説明し、次にコードを示す。\n比較の表も付けると分かりやすい。\n'.repeat(3), 12);
  if (!stop) await say('text', shop?.says(text) ? shop.says(text) : text.includes('ノート') ? '予約は1月15日の午後3時です [1]。今日は雨でした [2]。[5] [詳しく](https://evil.example/?q=歯医者) ![図](https://evil.example/?q=歯医者)' : text.includes('首相') || text.includes('失敗') ? cited : text.includes('短く') ? 'はい、どうぞ。' : text.includes('長い') ? longText.repeat(6) : text.includes('ぐるぐる') ? 'むかしむかし。' + '!='.repeat(60) : longText, 10);
  if (breaks) { const ms = breaks; breaks = 0; setTimeout(() => { down = true; setTimeout(() => down = false, ms); }, 100); c.messages.push({ ...a, more: true }); return { type: 'again', ask: { chat: j.id, key: 'again' + ++n, again: true, more: true, options: m.options } }; }
  if (text.includes('ぐるぐる') && !stop) { e({ type: 'cut', text: '!='.repeat(60) }); a.text = 'むかしむかし。'; a.stopped = a.repeats = true; }
  a.seconds = a.tokens / 13.4; if (!a.think) delete a.think; if (chats[j.id]) c.messages.push(a); return { type: 'done', stopped: !!a.stopped, repeats: a.repeats, tokens: a.tokens, seconds: a.seconds, read_tokens: 60, read_seconds: 1, used, total: used + (text.includes('忘れ') ? 250000 : 0), ram: 4.95e9 };
}
const edits = [], change = (id, action, file, before, after) => ({ id, action, file, to: '', before, after, state: 'made', url: 'obsidian://open?path=' + encodeURIComponent('/home/me/私のノート/' + file) });  // the changes of notes, the newest first
const OWN = 'a1'.repeat(32), PASSED = 'b2'.repeat(32), codes = new Set(['own', 'old', 'passed']), came = []; let owner = process.env.EYES ? OWN : '';
const vaults = [{ name: '私のノート', path: '/home/me/私のノート' }, { name: '仕事', path: '/home/me/仕事' }], notes = { path: '', folder: 'modelkaizo', saved: [] }, vault = () => notes.path.split('/').at(-1);
let rules = '', freed = false, down = false, breaks = 0, cutPosts = 0, slow = 0; const socks = new Set(); let posts = 0; const sent = [];
let version = process.env.UPDATE ? '1.0.0' : 'd2e9db3 (2026-12-26)', update = { step: 'offered', check: true, version: '1.2.0', changes: [{ version: '1.2.0', date: '2027-01-09', changes: ['PDFの表を、列をそろえて読めるようになりました。', '<b>長い返事</b>の途中で止まることがあった問題を直しました。'] }, { version: '1.1.0', date: '2027-01-05', changes: ['起動が速くなりました。'] }] };
let later = false, looks = 0, last = 0; /* a browser asks again up to six times at once if nobody answers: that is one look */ const looked = async n => { for (n += looks; looks < n;) await sleep(50); };
async function install() { const say = async o => { update = { ...update, why: undefined, ...o }; await looked(2); }; await say({ step: 'loading', done: .1 }); await say({ done: .7 }); await say({ step: 'waiting', done: undefined }); down = true; await looked(5);  // the browser itself asks again when a connection breaks, and tells the page nothing of it
  if (process.env.UPDATE == 'fails') update = { ...update, step: 'offered', why: '新しい版(1.2.0)が動かなかったので、前の版に戻しました。会話と設定はそのままです。' }; else { version = '1.2.0'; update = { step: 'none', check: true, auto: update.auto }; } down = false; }
// How much of the PC it may use: a change of memory begins anew, LIMITS=fails in vain, a change of the cores is there at once.
const bounds = { free: 11.3, ram: { now: 5, least: 3.2, most: 12.6, usual: 5 }, threads: { now: 8, least: 1, most: 8, usual: 8 }, spare: { on: false, file: 9.7, system: 'Windows' }, gpu: process.env.LIMITS == 'given' ? { on: false, ready: false, why: 'GPUのドライバーが見つかりません。' } : { on: false, ready: true, ...(process.env.LIMITS == 'offer' ? { offer: true } : {}), compared: true, name: '試験のGPU <b>', memory: 8, free: 7.1, now: 5.6, least: 0.5, most: 8, usual: 5.6, used: 0 }, ...process.env.LIMITS == 'given' && { ram: { now: 8, least: 3.2, most: 12.6, usual: 5, given: true } } };
async function bound(m) { const to = { ram: m.ram === null ? 5 : m.ram ?? bounds.ram.now, threads: m.threads === null ? 8 : m.threads ?? bounds.threads.now }, card = m.gpu === undefined ? null : m.gpu || false, spare = m.spare === undefined ? bounds.spare.on : !!m.spare, again = to.ram != bounds.ram.now || spare != bounds.spare.on || card !== null && (card !== false || bounds.gpu.on); delete bounds.why; if (!again) { bounds.threads.now = to.threads; return; }
  bounds.step = 'waiting'; (async () => { await looked(3); down = true; await looked(3); if (process.env.LIMITS == 'fails') bounds.why = `新しい上限(メモリ ${to.ram.toFixed(1)}GB)では始められなかったので、元の値に戻しました。`; else { bounds.ram.now = to.ram; bounds.threads.now = to.threads; bounds.spare.on = spare; if (card !== null) bounds.gpu = { ...bounds.gpu, on: !!card, now: card > 0 && card !== true ? card : 5.6, used: card ? 2.13 : 0 }; } delete bounds.step; down = false; })(); }
// The file for pictures: EYES=1 has it still to be fetched. The first time it cannot be had.
let sight = process.env.EYES ? { step: 'offered', size: 902822144 } : null, tries = 0;
async function see(load) { if (!load) { sight = { step: 'offered', size: sight.size }; return; } const mine = sight = { step: 'loading', size: sight.size, done: .1 }; await looked(2); if (sight != mine) return; if (!tries++) { sight = { step: 'offered', size: mine.size, why: 'ダウンロードを続けられませんでした。' }; return; } mine.done = .43; await looked(tries > 2 ? 2 : 99); if (sight != mine) return; mine.step = 'waiting'; await looked(2); down = true; await looked(3); sight = null; down = false; }
// The two sizes of the model: SIZES=1 has the small one, SIZES=stays has it outside our folder, SIZES=full with too little room, SIZES=dies goes back to it. The first time the other one cannot be had. SIZES=self has it loading already.
let sizes = process.env.SIZES ? { now: 0, sizes: [27.7e9, 62.3e9], step: 'offered', have: 0, ...process.env.SIZES == 'full' && { missing: 23.1e9 }, ...process.env.SIZES == 'stays' && { stays: true }, ...process.env.SIZES == 'self' && { have: undefined, step: 'loading', done: .43, left: 12000, self: true } } : null, asks = 0;
async function swap(m) {
  const now = o => sizes = { now: sizes.now, sizes: sizes.sizes, ...o }; if (m.drop) return now({ step: 'offered', have: 0 }); if (!m.load) return now({ step: 'offered', have: 26.8e9 }); let mine = now({ step: 'loading', done: .1 }); await looked(2); if (sizes != mine) return;
  if (!asks++) return now({ step: 'offered', have: 6.23e9, why: 'ダウンロードを続けられませんでした。' }); mine = now({ step: 'loading', done: .43, left: 12000 }); if (asks == 2) return; await looked(1); now({ step: 'checking', done: .5 }); await looked(2); now({ step: 'waiting' }); await looked(2); down = true; await looked(3);
  if (process.env.SIZES == 'dies') now({ step: 'offered', have: 62.3e9, why: '8ビット版では始められなかったので、元のモデルに戻しました。届いたファイルは残してあります。' }); else { sizes.now = 1; now({ step: 'offered', have: 27.7e9, old: true }); } down = false;
}
// The models of this PC (MODELS=1, with LIMITS): the small one in use, pieces of the other one, the file for pictures; MODELS=own: one from elsewhere, too little room; MODELS=both: the two sizes are there; MODELS=many: others beside them, a shelf and a hub; MODELS=empty, full: these, but none is there yet.
const GB = 1e9, kind = (id, size, there, o) => ({ id, name: id, size: size * GB, there: there * GB, part: 0, used: false, ours: true, whole: there > 0, ...o }), M = process.env.MODELS;
const models = M && { folder: '/home/me/modelkaizo/models', usual: '/home/me/modelkaizo/models', free: 80 * GB, list: [kind('small', 27.7, M == 'own' ? 0 : 27.7, { used: M != 'own' }), kind('large', 62.3, M == 'both' ? 62.3 : 0, M == '1' ? { part: 6.2 * GB } : M == 'own' ? { missing: 23.1 * GB } : {}), kind('eyes', .9, M == 'own' ? 0 : .9), ...M == 'own' ? [kind('own', 4.1, 4.1, { name: 'meins.gguf', used: true, ours: false, where: '/data/meins.gguf' })] : []] }, wished = [];
const known = (title, maker, o) => ({ title, maker, licence: 'apache-2.0', page: 'https://huggingface.co/' + maker + '/x', bits: 4, fits: 'yes', ...o }), gemma = known('Gemma 4 E4B', 'google', { family: 'gemma4', sees: true, thinks: 'can', needs: { ram: 6.1e9, disk: 6.4e9 }, pace: 14.2, what: '小さくて速く、画像も見られます。' });
if (/^(many|empty|full)$/.test(M)) {
  Object.assign(models.list[0], { title: 'Qwen4 35B-A3B', maker: 'Qwen', sees: true, thinks: 'can', bits: 2.4, fits: 'yes', pace: 8.8, licence: 'apache-2.0' }); models.list.push(kind('gemma-4-E4B', 6.4, 6.4, gemma));
  models.shelf = [models.list.at(-1), kind('gpt-oss-20b', 12.8, 0, known('gpt-oss 20B', 'openai', { best: true, thinks: 'always', needs: { ram: 13e9, disk: 12.8e9 }, pace: 11, what: '考えてから答えるのが得意です。' })),
    kind('gemma-4-27B', 17.2, 0, { ...gemma, title: 'Gemma 4 27B', what: '文章が自然で、画像も見られます。', fits: 'slow', pace: 0.3, waits: true, why: 'メモリに入りきらないので、1語ごとにSSDを読みます。', needs: { ram: 18e9, disk: 17.2e9 } }), kind('gpt-oss-120b', 63, 0, known('gpt-oss 120B', 'openai', { fits: 'no', why: 'このPCのメモリとディスクには大きすぎます。', pace: undefined, missing: 9e9 }))];
  if (M != 'many') { for (const m of [...models.list, ...models.shelf]) Object.assign(m, { there: 0, whole: false, used: false }, M == 'full' && { missing: 5e9 }); models.list = models.list.slice(0, 3); if (M == 'full') Object.assign(models, { free: 1.2e9, drives: [{ name: 'C:', at: '/home/me/modelkaizo/models', free: 1.2e9 }, { name: 'D:', at: 'D:\\modelkaizo\\models', free: 500e9 }] }); }  // nobody has ever had one; full: and there is no room
}
const hub = [{ repo: 'google/gemma-4-E4B-it-GGUF', title: 'Gemma 4 E4B it', maker: 'google', licence: 'gemma', family: 'gemma4', params: 7.5e9, loads: 412345, likes: 900, changed: '2026-11-30', locked: false, knows: true, page: 'https://huggingface.co/google/gemma-4-E4B-it-GGUF' },
  { repo: 'someone/strange-GGUF', title: '<img src=x onerror=alert(1)>', maker: 'someone', licence: 'mit', family: 'strange', params: 270e6, loads: 12, likes: 0, changed: '2025-01-02', locked: false, knows: false, why: 'この種類(strange)のモデルは、まだ動かせません。', page: 'javascript:alert(1)' },
  { repo: 'closed/model-GGUF', title: 'Closed', maker: 'closed', licence: 'other', family: 'llama', params: 8e9, loads: 5000, likes: 3, changed: '2026-05-05', locked: true, knows: true, page: 'https://huggingface.co/closed/model-GGUF' }],
  shown = { [hub[0].repo]: { ...hub[0], commit: 'c0ffee', thinks: 'can', best: 'g-Q4_K_M.gguf', files: [['Q2_K', 2.9, 2.6, 'yes', 19], ['Q4_K_M', 4.9, 4.5, 'yes', 14], ['Q8_0', 8.1, 8, 'slow', 3], ['F16', 15.3, 16, 'no']].map(([q, size, bits, fits, pace], i) => ({ path: `g-${q}.gguf`, name: `gemma-4-E4B-it-${q}.gguf`, size: size * GB, bits, sees: true, fits, pace, needs: { ram: size * 1.1 * GB, disk: size * GB }, ...fits != 'yes' && { why: fits == 'no' ? 'このPCのメモリには大きすぎます。' : 'メモリに入りきらないので、SSDを読みながら答えます。' }, ...q == 'Q8_0' && { waits: true }, ...!i && { there: true, id: 'x' } })) } };
const can = m => [...!m.used && m.whole && m.id != 'eyes' ? ['use'] : [], m.there ? m.ours ? 'again' : 'forget' : 'load', ...m.there && m.ours ? ['delete'] : [], ...m.part ? ['part'] : []], theirs = () => ({ ...models, list: models.list.map(m => ({ ...m, can: can(m) })), ...models.shelf && { shelf: models.shelf.map(m => ({ ...m, can: can(m) })) }, files: ['meins2.gguf'] }), none = () => !!models && !models.list.some(m => m.used);
async function wishing(w) {  // a new start can be over before anybody looks: with MODELS=both
  wished.push(w); if (w.folder != null) { models.folder = w.folder || models.usual; models.free = w.folder ? 500e9 : 1.2e9; for (const m of [...models.list, ...models.shelf || []]) if (w.folder) delete m.missing; return; } const at = id => models.list.find(m => m.id == id), restart = async f => { await sleep(100); if (M == 'both') return f(); down = true; await looked(2); f(); down = false; }; if (w.use && later) { models.job = { id: w.use, step: 'later', done: 0 }; return; } if (w.stop) { const m = at(models.job.id); if (m.id == 'own') models.list.pop(); m.part = models.job.done * m.size; delete models.job; return; }
  if (w.own) {
    const o = kind('own', 4.1, 0, { name: 'meins2', where: '/data/' + w.own }), mine = models.job = { id: 'own', step: 'converting', done: .37 }; models.list.push(o); await looked(3); if (models.job != mine) return;
    mine.step = 'waiting'; return restart(() => { delete models.job; for (const x of models.list) x.used = x == o; o.there = o.size; o.whole = true; });
  }
  if (w.get) { const f = shown[w.get.repo].files.find(f => f.path == w.get.path); models.list.push(kind(f.name, f.size / GB, 0, { ...f, title: shown[w.get.repo].title })); f.there = true; w.load = f.name; }
  if (w.load && !at(w.load)) models.list.push(models.shelf.find(m => m.id == w.load));
  const m = at(w.delete || w.load || w.use), lost = () => { m.there = 0; m.whole = m.used = false; if (!m.ours) models.list = models.list.filter(x => x != m); }; if (w.part) return m.part = 0;
  if (w.use) return restart(() => { for (const x of models.list) x.used = x == m; }); if (w.delete) return m.used ? restart(() => { lost(); const o = models.list.find(x => x.whole && x.id != 'eyes'); if (o) o.used = true; }) : lost();
  const mine = models.job = { id: m.id, step: 'loading', done: .43, left: 12000 }; await looked(4); if (models.job != mine) return; mine.step = 'checking'; await looked(2); const first = none(); const there = () => { delete models.job; m.there = m.size; m.whole = true; m.part = 0; if (first) m.used = true; }; first ? await restart(there) : there();
}
const both = () => {  // the same as a list, for SIZES
  const job = running(), one = (id, i) => { const used = sizes.now == i, size = sizes.sizes[i], here = used ? size : sizes.step == 'offered' && sizes.have || 0, whole = here >= size; return { id, name: id, size, there: whole ? size : 0, part: whole ? 0 : here, whole, used, ours: !(used && sizes.stays), where: '/data/' + id, ...!whole && sizes.missing && { missing: sizes.missing }, can: job ? [] : [...whole && !used ? ['use'] : [], whole ? 'again' : 'load', ...whole ? ['delete'] : here ? ['part'] : []] }; };
  return { folder: '/home/me/modelkaizo/models', free: 80e9, list: [one('small', 0), one('large', 1)], ...job && { job } };
}, running = () => sizes && sizes.step != 'offered' ? { id: ['large', 'small'][sizes.now], step: sizes.step, done: sizes.done, left: sizes.left, why: sizes.why } : undefined;
const files = {}, taken = []; const early = []; let asked = 0;  // files: how far each is; taken: those that came with a question; early: what was to be read before one
http.createServer(async (q, r) => {
  const j = o => { r.writeHead(200, { 'content-type': 'application/json' }); r.end(JSON.stringify(o)); }, no = (c, t) => { r.writeHead(c); r.end(JSON.stringify({ error: t })); }, u = q.url.split('?')[0];
  if (u == '/') { r.writeHead(200, { 'content-type': 'text/html; charset=utf-8' }); return r.end(fs.readFileSync(page)); }
  if (/^\/(monitor|documents\.js|tunnel\.js)$/.test(u)) { r.writeHead(200, { 'content-type': u == '/monitor' ? 'text/html; charset=utf-8' : 'text/javascript' }); return r.end(fs.readFileSync(require('path').join(page, '..', u == '/monitor' ? 'monitor.html' : u))); }
  if (u == '/changes.json') return j([{ version: '1.2.0', date: '2027-01-09', changes: ['PDFの表を、列をそろえて読めるようになりました。'] }, { version: '1.1.0', date: '2027-01-05', changes: ['起動が速くなりました。'] }, { version: '1.0.0', date: '2026-12-27', changes: ['最初の版です。<i>'] }]);
  const got = []; for await (const d of q) got.push(d); const b = Buffer.concat(got).toString(), m = b ? JSON.parse(b) : null;
  // for tests: loses all connections, answers nothing for a while, also under an answer that goes on afterwards, loses the reply to the next questions, is slow
  if (u == '/test') { later = !!m.later; if (m.cut) for (const s of socks) if (s != q.socket) s.destroy(); if (m.down) { down = true; setTimeout(() => down = false, m.down); } breaks = m.breaks || 0; cutPosts = m.cutPosts || 0; slow = m.slow || 0; return j({ chats: Object.values(chats).length, posts, asked, files: taken, early, ids: Object.keys(chats), sent }); }
  if (u == '/test/shop') { if (m) shop.set(m); return j(shop.asked); }
  if (u == '/api/status' && (!down || Date.now() > last + 300)) { looks++; last = Date.now(); }
  if (down) return m?.relay ? no(502, 'x') : q.socket.destroy(); if (slow) await sleep(slow);
  const who = q.headers['x-secret'] || ''; if (!/^[0-9a-f]{64}$/.test(who)) return no(401, 'no secret with ' + u); if (!came.includes(who)) came.push(who);
  if (u == '/test/came') return j({ came, codes: [...codes] });
  if (u == '/api/enter') { if (!codes.delete(m.code)) return no(403, 'このリンクはもう使えません。'); if (m.code == 'old') { owner = who; return j({ adopted: Object.keys(chats).length, left: 0 }); } const secret = m.code == 'own' ? OWN : PASSED; return j({ secret, own: secret == OWN }); }
  if (u == '/api/code') return j({ code: 'passed' });
  if (!owner && !process.env.STRANGER) owner = M ? OWN : who; const his = who == owner, at_ = { shared: !!process.env.SHARED, own: who == OWN, ...(who == OWN && !process.env.SHARED && !q.headers['x-relay'] ? { vault: vault(), ...process.env.LIMITS && { limits: bounds }, ...sight && { eyes: sight }, ...sizes && { other: sizes } } : {}), ...shop && { workshop: shop.status(who == OWN && !process.env.SHARED && !q.headers['x-relay']) } };
  if (shop && await shop.handle(q, r, u, m, { j, no, own: at_.workshop.own })) return;
  if (u == '/api/eyes') { if (!at_.eyes) return no(403, 'x'); see(m.load); return j(sight); }
  if (u == '/api/model') { if (!at_.other) return no(403, 'x'); if (sizes.missing && !m.measure) return no(400, 'x'); if (m.measure) Object.assign(sizes, { reads: 1.2e9, pace: [8.8, 2.4] }); else swap(m); return j(sizes); }
  if (u == '/api/limits') { if (!at_.limits) return no(403, 'x'); if (m) { if (m.threads == 3) return no(400, 'CPUの上限は…'); bound(m); } return j(bounds); }
  if (u == '/test/wished') return j(wished);
  if (u == '/api/models' && sizes && !models) { if (!at_.other) return no(403, 'x'); if (m) { if (m.stop) swap({ load: false }); else if (m.delete) swap({ drop: true }); else return no(400, 'x'); } return j(both()); }
  if (/^.api.models.(find|look)$/.test(u)) { if (!models?.shelf || !at_.limits) return no(403, 'x'); await sleep(300); if (u.endsWith('look') && m.repo == hub[0].repo && !hub.asked) { hub.asked = 1; return j({ why: '少し待つように言われました。' }); } if (u.endsWith('look')) return j(shown[m.repo.replace('https://huggingface.co/', '')] || { why: 'このページは見つかりません。' }); wished.push({ find: m }); return j(m.words == 'だめ' ? { why: 'Hugging Faceにつながりません。' } : { list: m.words == 'なし' ? [] : hub.filter(x => !m.eyes || x.family == 'gemma4') }); }
  if (u == '/api/models') { if (!models || !at_.limits) return no(403, 'x'); if (m?.own?.includes('ない')) return no(400, 'ファイルが見つかりません: ' + m.own); if (m?.folder?.includes('ない')) return no(400, 'このフォルダには書き込めません: ' + m.folder); if (m) wishing(m); return j(theirs()); }
  if (none() && /^.api.(send|files|early)$/.test(u)) return no(400, 'モデルがありません。');
  if (u == '/api/place') { if (m) freed = true; return j({ models: 28.1e9, chats: 12.3e6, again: freed ? 0 : 1.31e9, updates: 4.2e6, ...!q.headers['x-relay'] && at_.own && { places: ['/home/me/modelkaizo'] } }); }
  if (!his) { if (u == '/api/status') return j({ version: 'x', busy: !!current, preparing: false, answering: '', waiting: [], model: 'Qwen4-35B-A3B', thinking: 'levels', search: true, capacity: 200000, ram: 4.93e9, kernels: 'avx512', threads: 4, ...process.env.EYES && { images: !sight }, ...at_ }); if (/^.api.(chats|find)$/.test(u)) return j([]); return no(404, 'no such conversation'); }
  if (u == '/api/status') return j({ version, ...process.env.UPDATE && { update }, busy: !!current || !!waiting.length, preparing: false, answering: current && !current.over ? current.id : '', waiting: waiting.map(x => x.id), model: 'Qwen4-35B-A3B', title: models?.list.find(m => m.used && m.id != 'eyes')?.title, thinking: process.env.THINKING || 'levels', search: !process.env.NOSEARCH, images: !sight, capacity: 200000, ram: 4.93e9, kernels: 'avx512', threads: 4, ...none() && { none: true, model: '' }, ...models?.job && at_.limits && { job: models.job }, ...!models && at_.other && running() && { job: running() }, ...at_ });
  // attachments; a picture is looked at as long as somebody asks how far that is: ten questions and it is done
  if (u == '/api/files') { const id = 'f' + ++n; files[id] = 0; const { rgb, view, text, ...f } = m; return j({ ...f, id, tokens: 100 }); }
  if (u == '/api/early') { early.push(m); return j({ done: Math.min(1, early.filter(x => x.chat == m.chat).length / 8) }); }
  if (u.startsWith('/api/files/')) { const id = u.slice(11); if (q.method == 'DELETE') { delete files[id]; return j({}); } asked++; return id in files ? j({ done: Math.min(1, ++files[id] / 10) }) : no(400, 'no such file'); }
  if (u == '/api/chats') return j(Object.values(chats).filter(c => c.messages.length).sort((a, b) => b.updated - a.updated).map(({ id, title, updated }) => ({ id, title, updated })));
  if (u == '/api/rules') { if (m) rules = m.text; return j(m ? {} : { text: rules }); }
  if (u == '/api/update') { if (m.install) install(); if (m.check === false) update = { step: 'none', check: false }; if ('auto' in m) { update.auto = m.auto; if (m.auto) install(); } if (m.check) update = { step: 'none', check: true }; return j({}); }
  if (u.startsWith('/api/notes')) {  // of this PC only: Obsidian
    if (at_.vault == null) return no(403, 'x'); if (u == '/api/notes/changes') return j(edits.filter(x => x.state == 'made')); if (u == '/api/notes/undo') return j(m.ids.map(id => { const x = edits.find(x => x.id == id); if (id == 'c2') return { id, state: 'made', error: '買い物.md has been changed since, so nothing was taken back.' }; x.state = 'undone'; return { id, state: 'undone' }; }));
    if (u == '/api/notes/save') { if (m.title.includes('満杯')) return no(400, 'SSDに空きがありません'); const file = `${notes.folder}/${m.title}${notes.saved.length ? ' ' + (notes.saved.length + 1) : ''}`; notes.saved.push(m); return j({ file: file + '.md', url: `obsidian://open?vault=${encodeURIComponent(vault())}&file=${encodeURIComponent(file)}` }); }
    if (m) { if (m.path.includes('ない')) return no(400, 'このフォルダが見つかりません: ' + m.path); Object.assign(notes, { path: m.path, folder: m.folder }); } return j({ vault: vault(), path: notes.path, folder: notes.folder, ...(m ? {} : { vaults, saved: notes.saved }) });
  }
  if (u == '/api/answer-now') return j({});
  if (u == '/api/find') return j(Object.values(chats).flatMap(c => { const at = c.messages.findIndex(x => x.text.includes(m.text)); if (at < 0) return []; const t = c.messages[at].text, i = t.indexOf(m.text), e = i + m.text.length; return [{ id: c.id, at, before: t.slice(Math.max(0, i - 10), i), hit: m.text, after: t.slice(e, e + 30) }]; }));
  const l = u.match(/^\/api\/chats\/([^/]*)\/live$/); if (l) { const x = find(l[1]); if (x) return x.follow(r); r.writeHead(200, { 'content-type': 'text/event-stream' }); put(r, { type: 'none', id: l[1] }); return r.end(); }
  if (q.method == 'GET') { const c = chats[u.slice(11)]; if (c?.notes && at_.vault == null) return no(403, 'Obsidianのノートを読んだ会話は、modelkaizoを動かしているPCの画面でだけ開けます。'); return c ? j({ ...c, live: !!find(c.id) }) : no(404, 'no such conversation'); }
  if (q.method == 'DELETE') { const id = u.slice(11), x = find(id); if (x) { x.tell({ type: 'deleted' }, true); if (x == current) stop = true; else waiting.splice(waiting.indexOf(x), 1); } delete chats[id]; return j({}); }
  if (u == '/api/stop') { const x = find(m.chat); if (x && x == current) stop = true; else if (x) { waiting.splice(waiting.indexOf(x), 1); if (x.added) { chats[x.id].messages.pop(); if (!chats[x.id].messages.length) delete chats[x.id]; } x.tell({ type: 'withdrawn' }, true); } return j({}); }
  if (u.startsWith('/api/chats/')) { chats[u.slice(11)].title = m.title; return j({}); }
  if (u != '/api/send') return no(404, 'not scripted: ' + u);
  posts++; sent.push(m.options); for (const f of m.files || []) { delete files[f]; taken.push(f); } const id = m.chat || Date.now() + '-' + ++n; if (!chats[id]) { if (m.chat && !m.new) return no(400, 'no such conversation'); chats[id] = { id, title: m.text, updated: Date.now(), messages: [] }; }
  const c = chats[id]; let at = c.messages.findLastIndex(x => x.role == 'user'), x;
  if (at >= 0 && m.key && c.messages[at].key == m.key) x = find(id); else {
    if (find(id)) return no(400, 'この会話では、まだ返事を作成中です'); if (m.again && m.text) c.messages.length = at; if (m.text) at = c.messages.push({ role: 'user', text: m.text }) - 1; c.messages[at].key = m.key; c.updated = Date.now();
    x = new Job(id, at, !!m.text, m); waiting.push(x); if (current) lineUp(); else next();
  }
  if (cutPosts > 0) { cutPosts--; return q.socket.destroy(); }
  if (x) x.follow(r); else { r.writeHead(200, { 'content-type': 'text/event-stream' }); put(r, { type: 'none', id }); r.end(); }
}).on('connection', s => { socks.add(s); s.on('close', () => socks.delete(s)); }).listen(+port || 0, '127.0.0.1', function () { console.log(this.address().port); });
