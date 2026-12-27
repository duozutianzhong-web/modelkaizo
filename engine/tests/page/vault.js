// The real page beside a running engine: node vault.js ADDRESS SECRET QUESTION asks with notes and waits for the answer, for which the page has to
// read files of the vault. Without arguments: whether there is a browser. Used by ../notes.py
let chromium; try { ({ chromium } = require('playwright')); } catch { process.exit(77); }
(async () => {
  const [U, secret, question] = process.argv.slice(2), b = await chromium.launch(); if (!U) { await b.close(); return; }
  const c = await b.newContext(), p = await c.newPage(), asked = []; let bad = 0; p.on('pageerror', e => { bad++; console.error(e.message); }); p.on('request', q => { if (q.url().includes('/api/notes/file/')) asked.push(q.method()); });
  await c.addInitScript(s => localStorage.setItem('secret', s), secret); await p.goto(U); await p.waitForFunction(() => typeof info != 'undefined' && info.vault && $('go') && !$('withnotes')?.hidden); await p.evaluate(() => { if (!readsNotes()) document.querySelector('#notes').click(); });
  await p.fill('#text', question); await p.click('#go'); await p.waitForFunction(() => msgs.length == 2 && !document.body.classList.contains('busy'), null, { timeout: 60000 });
  const said = await p.evaluate(() => document.querySelector('.bot').innerText); const ok = !bad && asked.join() == 'GET,POST,GET,POST' && said.includes('イカ'); console.log(ok ? 'ok     the page fetches and answers for each file' : 'FAILED ' + asked.join() + ' ' + said); await b.close(); process.exit(ok ? 0 : 1);
})().catch(e => { console.error(e); process.exit(1); });
