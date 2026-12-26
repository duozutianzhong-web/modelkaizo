// The scripted engine behind the real relay: worker.js in an imitation of Cloudflare, agent.mjs, and here the engine's end of the tunnel once more,
// written after the description in tunnel.h with Node's own cryptography. Keeps what passed through the relay and what was really said.
const crypto = require('crypto'), http = require('http'), path = require('path'), { spawn } = require('child_process'), share = path.join(__dirname, '../../../tools/share');
const pair = () => { const { privateKey: k, publicKey: p } = crypto.generateKeyPairSync('x25519'), known = Buffer.from(p.export({ format: 'jwk' }).x, 'base64url'); return { known, with: b => crypto.diffieHellman({ privateKey: k, publicKey: crypto.createPublicKey({ key: { kty: 'OKP', crv: 'X25519', x: b.toString('base64url') }, format: 'jwk' }) }) }; };
const derived = (salt, key, what) => Buffer.from(crypto.hkdfSync('sha256', key, salt, 'modelkaizo tunnel 1 ' + what, 32)), nonce = n => { const b = Buffer.alloc(12); b.writeUInt32BE(n, 8); return b; };
const PAGES = ['/', '/monitor', '/documents.js', '/tunnel.js', '/changes.json'];

exports.relay = async (port, KEY = 'opens-the-page') => {
  const { cloud, listen } = await import('file://' + share + '/cloud.mjs'), lasting = pair(), passing = pair(), seen = new Set(), heard = [], said = [], secrets = new Set();
  const door = http.createServer(async (q, a) => {
    const parts = []; for await (const d of q) parts.push(d); const raw = Buffer.concat(parts);
    const on = (method, url, headers, body, begin, more, end) => { const r = http.request({ port, host: '127.0.0.1', method, path: url, headers }, async x => { begin(x); x.on('error', () => a.destroy()); x.on('data', more); x.on('end', () => x.complete ? end() : a.destroy()); x.on('close', () => { if (!x.complete) a.destroy(); }); }); r.on('error', () => a.destroy()); a.on('close', () => r.destroy()); r.end(body); };
    if (PAGES.includes(q.url)) return on('GET', q.url, {}, undefined, x => a.writeHead(x.statusCode, { 'content-type': x.headers['content-type'] }), d => a.write(d), () => a.end());
    const b = Buffer.from(raw.toString(), 'base64'), B = b.subarray(0, 32), P = b.subarray(32, 64), no = () => { a.writeHead(400); a.end(); }; if (!/^\/api\/sealed(\/lapse)?$/.test(q.url) || !q.headers['x-relay']) return no();
    let n = 0; const frame = (key, kind, d) => { const p = Buffer.concat([Buffer.from([kind]), d, Buffer.from([128])]), c = crypto.createCipheriv('aes-256-gcm', key, nonce(n++)), s = c.update(Buffer.concat([p, Buffer.alloc((128 - (p.length + 16) % 128) % 128)])); c.final(); return Buffer.concat([s, c.getAuthTag()]).toString('base64') + '\n'; };
    const head = (status, type) => Buffer.from(JSON.stringify({ status, type, now: Date.now() / 1000, key: passing.known.toString('hex') })), salt = Buffer.concat([lasting.known, B]), one = lasting.with(B), nothing = Buffer.alloc(0);
    if (b.length == 32) { const R = crypto.randomBytes(32), k = derived(Buffer.concat([salt, R]), one, 'again'); a.writeHead(409); return a.end(R.toString('base64') + '\n' + frame(k, 0, head(409, '')) + frame(k, 2, nothing)); }
    if (!P.equals(passing.known) || seen.has(B.toString('hex'))) return no(); const all = Buffer.concat([salt, P]), key = Buffer.concat([one, passing.with(B)]); let m;
    try { const d = crypto.createDecipheriv('aes-256-gcm', derived(all, key, 'question'), nonce(0)); d.setAuthTag(b.subarray(-16)); m = Buffer.concat([d.update(b.subarray(64, -16)), d.final()]); } catch { return no(); } seen.add(B.toString('hex'));
    m = m.subarray(0, m.lastIndexOf(128)); const at = m.indexOf(10, 32), secret = m.subarray(0, 32).toString('hex'), h = JSON.parse(m.subarray(32, at)), body = m.subarray(at + 1), k = derived(all, key, 'answer'); secrets.add(secret); said.push(h.path, body.toString());
    on(h.method, h.path, { 'x-secret': secret, 'content-type': h.type, 'x-relay': '1' }, body, x => { a.writeHead(200, { 'content-type': 'text/plain' }); a.write(frame(k, 0, head(x.statusCode, x.headers['content-type'] || ''))); }, d => { said.push(d.toString()); a.write(frame(k, 1, d)); }, () => a.end(frame(k, 2, nothing)));
  });
  const AGENT = 'for-the-agent', now = { heard: x => heard.push(Buffer.from(x)) }, c = await cloud({ ACCESS_KEY: KEY, AGENT_KEY: AGENT }, now, 1, 'relay.localhost'), at = `http://127.0.0.1:${c.port}`;
  const agent = spawn(process.execPath, [share + '/agent.mjs'], { env: { ...process.env, SHARE_URL: at, SHARE_AGENT_KEY: AGENT, PORT: await listen(door), NODE_USE_ENV_PROXY: '' }, stdio: 'ignore' }), e = lasting.known.toString('hex');
  return { at: c.site, link: `key=${KEY}&e=${e}`, e, now, heard, said, secrets, end() { agent.kill(); c.server.closeAllConnections(); c.server.close(); door.closeAllConnections(); door.close(); } };
};
