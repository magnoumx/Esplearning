// Verify Classic icon-only menu_v2.html DOM integrity, JS syntax,
// signed envelope unwrapping, and strict appearance-only codec.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const htmlPath = new URL('../2_src_port/menu_v2.html', import.meta.url);
const html = readFileSync(htmlPath, 'utf8');

// 1. Structural & ID checks
const ids = [...html.matchAll(/\bid="([^"]+)"/g)].map(m => m[1]);
const dups = ids.filter((v, i) => ids.indexOf(v) !== i);
assert.deepEqual(dups, [], `Duplicate DOM IDs found: ${dups.join(', ')}`);

for (const target of [...html.matchAll(/\b(?:for|aria-controls|aria-labelledby)="([^"]+)"/g)].map(m => m[1])) {
  for (const id of target.split(/\s+/)) {
    assert.ok(ids.includes(id), `Missing referenced DOM id: ${id}`);
  }
}

const keys = new Set([...html.matchAll(/data-key="([^"]+)"/g)].map(m => m[1]));
assert.ok(keys.size >= 148, `Expected at least 148 data-key controls, got ${keys.size}`);
for (const requiredId of ['head', 'licline', 'rail', 'pages', 'nxSearch', 'prefAccents', 'hudPreview', 'profList', 'prefDownload', 'prefModal']) {
  assert.ok(ids.includes(requiredId), `Missing expected Classic menu element #${requiredId}`);
}
assert.ok(html.includes('nx-classic-shell-polish'), 'Missing Classic icon-only shell CSS');

// 2. Extract and syntax-check script
const scriptMatch = html.match(/<script>([\s\S]*?)<\/script>/);
assert.ok(scriptMatch, 'Missing <script> tag');
const script = scriptMatch[1];
new Function(script); // throws SyntaxError if invalid

// 3. Test strict appearance codec extracted from menu_v2.html
const codecStart = script.indexOf('const AP_KEY =');
const codecEnd = script.indexOf('function loadAP()');
assert.ok(codecStart >= 0 && codecEnd > codecStart, 'Appearance codec markers changed');
const ctx = vm.createContext({ TextEncoder, TextDecoder, atob, btoa });
vm.runInContext(script.slice(codecStart, codecEnd), ctx);
const run = code => vm.runInContext(code, ctx);

let codecChecks = 0;
for (const name of ['Classic', 'Minimal', 'High Contrast']) {
  assert.equal(run(`JSON.stringify(decodeAPCode(encodeAPCode(AP_BUILTINS[${JSON.stringify(name)}]))) === JSON.stringify(AP_BUILTINS[${JSON.stringify(name)}])`), true);
  ++codecChecks;
}
// Legacy plain-JSON import still works when strictly whitelisted
assert.equal(run(`decodeAPCode(JSON.stringify({bg:false,opacity:80,scale:90,motion:true})).opacity`), 80);
++codecChecks;

// Reject private, unknown, and out-of-range fields
for (const bad of [
  { sessionToken: 'secret' },
  { deviceId: 'hwid-1' },
  { password: 'x' },
  { hwid: 'abc' },
  { enabled: 1 },
  { version: 2 },
  { opacity: 50 },
  { opacity: 101 },
  { scale: 80 },
  { scale: 105 },
  { accent: '#FF0000' },
  { accent: 'red;display:none' },
  { bg: 'yes' },
  { motion: 1 }
]) {
  ctx.bad = bad;
  assert.throws(() => run('validateStrictAP({ ...AP_DEFAULT, ...bad })'), `Should reject ${JSON.stringify(bad)}`);
  ++codecChecks;
}
for (const badCode of ['', 'not-a-code', 'NXA2.abc', 'NXA1.!!!!', 'NXA1.' + 'A'.repeat(4200)]) {
  ctx.badCode = badCode;
  assert.throws(() => run('decodeAPCode(badCode)'), `Should reject code ${badCode.slice(0, 20)}`);
  ++codecChecks;
}
// Encoded private field inside NXA1 payload must also be rejected
ctx.badCode = 'NXA1.' + Buffer.from(JSON.stringify({ version: 1, bg: true, opacity: 100, scale: 100, motion: false, accent: '#00B501', sessionToken: 'leak' })).toString('base64url');
assert.throws(() => run('decodeAPCode(badCode)'), 'Should reject private field inside NXA1 payload');
++codecChecks;

// 4. Test signed envelope unwrapping in dispatch()
const dispStart = script.indexOf('function dispatch(data)');
const dispEnd = script.indexOf('const cut = data.indexOf(":");', dispStart);
assert.ok(dispStart >= 0 && dispEnd > dispStart, 'dispatch() unwrap seam missing');
const unwrapFn = new Function('data', script.slice(script.indexOf('{', dispStart) + 1, dispEnd) + '\nreturn data;');
const wrapped = JSON.stringify({ sig: 'a'.repeat(64), nonce: 7, ts: 1234, msg: 'state:{"auth_live":1,"auth_plan":"Pro"}' });
assert.equal(unwrapFn(wrapped), 'state:{"auth_live":1,"auth_plan":"Pro"}');
assert.equal(unwrapFn('toast:ok|Settings saved'), 'toast:ok|Settings saved');
assert.equal(unwrapFn('{malformed json'), '{malformed json');

console.log(`PASS classic menu_v2.html: ${ids.length} unique IDs, ${keys.size} keys, ${codecChecks} codec checks, signed envelope unwrap OK`);
