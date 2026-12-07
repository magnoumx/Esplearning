// APP-003 / APP-004 regression: worker rate limiter.
//
// Runs the real worker.js against an in-memory KV double. Proves:
//  - the limiter reads the RATE_LIMIT_KV binding (wrangler.toml's name);
//  - the 11th request in a window is throttled with Retry-After;
//  - the window is fixed (keyed by window index, TTL 2x window) and resets
//    when the window rolls over;
//  - concurrent requests inside one isolate never lose increments (the old
//    separate get/put race);
//  - a missing binding fails open and is logged;
//  - a KV error degrades to local-only counting instead of erroring out;
//  - download endpoints are rate limited too, and validation stays deny-all.
//
// NOTE: the worker's per-isolate counter is module state shared across all
// groups, so every group uses a distinct client IP to stay isolated.
//
// Run: node tools/test_worker_ratelimit.mjs [path-to-worker.js]

import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';

const workerPath = process.argv[2] || '3_server_cloudflare/worker.js';
const source = await readFile(workerPath, 'utf8');
const { default: worker } = await import(
  `data:text/javascript;base64,${Buffer.from(source).toString('base64')}`
);

const realDateNow = Date.now.bind(Date);

function fakeKV() {
  const kv = {
    store: new Map(),
    gets: 0,
    puts: 0,
    lastTtl: null,
    keysPut: [],
    failReads: false,
    failWrites: false,
  };
  kv.get = async (key) => {
    kv.gets += 1;
    if (kv.failReads) throw new Error('kv unavailable');
    return kv.store.has(key) ? kv.store.get(key) : null;
  };
  kv.put = async (key, value, opts) => {
    kv.puts += 1;
    if (kv.failWrites) throw new Error('kv unavailable');
    kv.lastTtl = opts ? opts.expirationTtl : null;
    kv.keysPut.push(key);
    kv.store.set(key, value);
  };
  return kv;
}

const req = (path, ip, init = {}) =>
  new Request(`https://audit.invalid${path}`, {
    headers: { 'cf-connecting-ip': ip },
    ...init,
  });

// --- 1. APP-003: the limiter must consult the RATE_LIMIT_KV binding. -------
{
  const kv = fakeKV();
  const res = await worker.fetch(
    req('/v1/loader/check', '198.51.100.1'), { RATE_LIMIT_KV: kv }, {});
  assert.equal(res.status, 200);
  assert.ok(kv.gets >= 1, 'limiter must read the RATE_LIMIT_KV binding');
  assert.ok(kv.puts >= 1, 'limiter must persist the count');
  console.log('PASS 1: limiter active on RATE_LIMIT_KV binding');
}

// --- 2. Limit: 10 allowed, 11th throttled with Retry-After. ----------------
{
  const kv = fakeKV();
  const statuses = [];
  let last = null;
  for (let i = 0; i < 11; i += 1) {
    last = await worker.fetch(
      req('/v1/loader/check', '198.51.100.2'), { RATE_LIMIT_KV: kv }, {});
    statuses.push(last.status);
  }
  assert.deepEqual(
    statuses.slice(0, 10),
    Array(10).fill(200),
    'first ten requests in the window are allowed'
  );
  assert.equal(statuses[10], 429, '11th request in the window is throttled');
  const body = JSON.parse(await last.text());
  assert.equal(body.error, 'Rate limit exceeded');
  const retryAfter = Number(last.headers.get('Retry-After'));
  assert.ok(retryAfter > 0 && retryAfter <= 3600, 'Retry-After within the window');
  assert.equal(body.retryAfter, retryAfter, 'body retryAfter matches header');
  assert.equal(kv.lastTtl, 7200, 'TTL is 2x the window so the key cannot expire mid-window');
  console.log('PASS 2: 429 after budget, Retry-After bounded, TTL 2x window');
}

// --- 3. Fixed window: rollover resets the count under a new key. -----------
{
  const kv = fakeKV();
  let t = 1_000_000_000;
  Date.now = () => t * 1000;
  try {
    for (let i = 0; i < 10; i += 1) {
      const r = await worker.fetch(
        req('/v1/loader/check', '198.51.100.3'), { RATE_LIMIT_KV: kv }, {});
      assert.equal(r.status, 200);
    }
    const inWindow = await worker.fetch(
      req('/v1/loader/check', '198.51.100.3'), { RATE_LIMIT_KV: kv }, {});
    assert.equal(inWindow.status, 429);
    const keyBefore = kv.keysPut[kv.keysPut.length - 1];

    t += 3601; // roll into the next fixed window
    const next = await worker.fetch(
      req('/v1/loader/check', '198.51.100.3'), { RATE_LIMIT_KV: kv }, {});
    assert.equal(next.status, 200, 'new window starts from zero');
    const keyAfter = kv.keysPut[kv.keysPut.length - 1];
    assert.notEqual(keyAfter, keyBefore, 'window index is part of the KV key');
    assert.equal(kv.store.get(keyAfter), '1', 'new window count restarts at 1');
    assert.ok(keyAfter.includes(':'), 'key carries the window index');
  } finally {
    Date.now = realDateNow;
  }
  console.log('PASS 3: fixed window keyed by index, resets on rollover');
}

// --- 4. APP-004: concurrent requests never lose increments. ----------------
{
  const kv = fakeKV();
  const batch = await Promise.all(
    Array.from({ length: 5 }, () =>
      worker.fetch(req('/v1/loader/check', '198.51.100.4'), { RATE_LIMIT_KV: kv }, {})
    )
  );
  for (const r of batch) assert.equal(r.status, 200);
  const finalKey = kv.keysPut[kv.keysPut.length - 1];
  assert.equal(
    kv.store.get(finalKey),
    '5',
    `five concurrent requests must persist count 5 (got ${kv.store.get(finalKey)})`
  );
  console.log('PASS 4: no lost increments under same-isolate concurrency');
}

// --- 5. Missing binding: fail open, logged, never throttles. ---------------
{
  const warnings = [];
  const origWarn = console.warn;
  console.warn = (msg) => warnings.push(String(msg));
  try {
    for (let i = 0; i < 20; i += 1) {
      const r = await worker.fetch(req('/v1/loader/check', '198.51.100.5'), {}, {});
      assert.equal(r.status, 200, 'fail-open: no binding means no throttling');
    }
    assert.ok(
      warnings.some((w) => w.includes('RATE_LIMIT_KV binding missing')),
      'missing binding is logged, never silent'
    );
  } finally {
    console.warn = origWarn;
  }
  console.log('PASS 5: missing binding fails open and is logged');
}

// --- 6. KV errors degrade to local-only counting, endpoints stay up. -------
{
  const kv = fakeKV();
  kv.failReads = true;
  const warnings = [];
  const origWarn = console.warn;
  console.warn = (msg) => warnings.push(String(msg));
  try {
    // First ten: served normally. The KV is down but the endpoint must not
    // 500 - it degrades to local-only counting, which throttles from the
    // 11th request exactly like the normal path.
    for (let i = 0; i < 10; i += 1) {
      const r = await worker.fetch(
        req('/v1/loader/check', '198.51.100.8'), { RATE_LIMIT_KV: kv }, {});
      assert.equal(r.status, 200, 'KV read failure must not error the endpoint');
    }
    const localThrottle = await worker.fetch(
      req('/v1/loader/check', '198.51.100.8'), { RATE_LIMIT_KV: kv }, {});
    assert.equal(localThrottle.status, 429,
      'local-only counting still throttles above the budget');
    // Read recovers: base loads (10), pending continues, still over budget.
    kv.failReads = false;
    const over = await worker.fetch(
      req('/v1/loader/check', '198.51.100.8'), { RATE_LIMIT_KV: kv }, {});
    assert.equal(over.status, 429, 'recovered KV preserves the counted budget');
    assert.ok(kv.puts >= 1, 'KV writes resume after recovery');
    assert.ok(warnings.some((w) => w.includes('KV read failed')),
      'KV read failure is logged');
  } finally {
    console.warn = origWarn;
  }
  console.log('PASS 6: KV outage degrades to local-only counting');
}

// --- 7. Download endpoints share the limiter; redirects preserved. ---------
{
  const kv = fakeKV();
  const first = await worker.fetch(
    req('/nexus-1.2.0.exe', '198.51.100.6'), { RATE_LIMIT_KV: kv }, {});
  assert.equal(first.status, 302);
  assert.ok(first.headers.get('Location'), 'allowed download still redirects');
  for (let i = 0; i < 10; i += 1) {
    await worker.fetch(req('/nexus-1.2.0.exe', '198.51.100.6'), { RATE_LIMIT_KV: kv }, {});
  }
  const throttled = await worker.fetch(
    req('/nexus-1.2.0.exe', '198.51.100.6'), { RATE_LIMIT_KV: kv }, {});
  assert.equal(throttled.status, 429, 'download endpoints are rate limited');
  const driver = await worker.fetch(
    req('/nexus-driver-1.2.0.sys', '198.51.100.6'), { RATE_LIMIT_KV: kv }, {});
  assert.equal(driver.status, 429, 'driver download shares the per-IP budget');
  console.log('PASS 7: downloads rate limited, redirect preserved');
}

// --- 8. Key validation stays deny-all; throttles only above the budget. ----
{
  const kv = fakeKV();
  for (let i = 0; i < 10; i += 1) {
    const r = await worker.fetch(
      req('/v1/keys/validate', '198.51.100.7', { method: 'POST', body: '{"key":"x"}' }),
      { RATE_LIMIT_KV: kv }, {});
    assert.equal(r.status, 503, 'validation denies every request below the budget');
  }
  const over = await worker.fetch(
    req('/v1/keys/validate', '198.51.100.7', { method: 'POST', body: '{"key":"x"}' }),
    { RATE_LIMIT_KV: kv }, {});
  assert.equal(over.status, 429, 'validation throttles above the budget');
  const text = await over.text();
  assert.ok(!text.includes('"x"'), 'throttle response reflects no credentials');
  console.log('PASS 8: validation deny-all under the budget, 429 above it');
}

console.log('PASS: 8 rate-limit regression groups, no network calls');
