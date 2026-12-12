// Verify defensive hardening of 3_server_cloudflare/worker.js:
// - security headers, 405 method enforcement, honest signedMetadataReady=false
// - strict fail-closed on non-HTTPS upstream
// - media type, payload size, and schema validation when upstream is configured
// - authoritative upstream delegation (valid, revoked, outage, malformed reply)
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';

const source = await readFile('3_server_cloudflare/worker.js', 'utf8');
const { default: worker } = await import(
  `data:text/javascript;base64,${Buffer.from(source).toString('base64')}`
);

// 1. Security headers + honest signedMetadataReady flag + driverSignature defined
{
  const res = await worker.fetch(new Request('https://audit.invalid/v1/loader/check'), {}, {});
  assert.equal(res.status, 200);
  assert.equal(res.headers.get('X-Content-Type-Options'), 'nosniff');
  assert.equal(res.headers.get('Referrer-Policy'), 'no-referrer');
  assert.equal(res.headers.get('X-Frame-Options'), 'DENY');
  const data = await res.json();
  assert.equal(data.signedMetadataReady, false);
  assert.equal(typeof data.binaries.driver.signature, 'string');
}

// 2. Method enforcement returns 405 with Allow header
{
  const res = await worker.fetch(new Request('https://audit.invalid/v1/keys/validate', { method: 'GET' }), {}, {});
  assert.equal(res.status, 405);
  assert.equal(res.headers.get('Allow'), 'POST');
  assert.equal(res.headers.get('Cache-Control'), 'no-store');

  const res2 = await worker.fetch(new Request('https://audit.invalid/v1/loader/check', { method: 'POST' }), {}, {});
  assert.equal(res2.status, 405);
  assert.equal(res2.headers.get('Allow'), 'GET');
}

// 3. Non-HTTPS upstream URL is refused (fail-closed 503)
{
  const res = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ key: 'TEST-KEY' }),
    }),
    { AUTH_UPSTREAM_URL: 'http://insecure.invalid/verify', AUTH_UPSTREAM_TOKEN: 'tok' },
    {}
  );
  assert.equal(res.status, 503);
}

// 4. Configured HTTPS upstream enforces media type, size, schema, and delegates cleanly
const baseEnv = {
  AUTH_UPSTREAM_URL: 'https://auth.internal.invalid/verify',
  AUTH_UPSTREAM_TOKEN: 'secret-token',
};

{
  // Wrong Content-Type -> 415
  const r415 = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: '{"key":"ABC"}',
    }),
    baseEnv,
    {}
  );
  assert.equal(r415.status, 415);

  // Oversized body -> 413
  const r413 = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ key: 'A'.repeat(2200) }),
    }),
    baseEnv,
    {}
  );
  assert.equal(r413.status, 413);

  // Malformed JSON / missing key -> 400
  for (const bad of ['{', '{}', '{"key":123}', JSON.stringify({ key: 'A'.repeat(129) })]) {
    const r400 = await worker.fetch(
      new Request('https://audit.invalid/v1/keys/validate', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: bad,
      }),
      baseEnv,
      {}
    );
    assert.equal(r400.status, 400);
    assert.equal(r400.headers.get('Cache-Control'), 'no-store');
  }

  // Upstream valid -> 200 without reflecting key
  const r200 = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ key: 'REAL-SECRET-KEY', hwid: 'HWID123' }),
    }),
    {
      ...baseEnv,
      AUTH_FETCH: async (url, init) => {
        assert.equal(url, baseEnv.AUTH_UPSTREAM_URL);
        assert.equal(init.headers.Authorization, 'Bearer secret-token');
        return new Response(JSON.stringify({ valid: true, plan: 'Pro', expiresAt: 1900000000 }), { status: 200 });
      },
    },
    {}
  );
  assert.equal(r200.status, 200);
  const t200 = await r200.text();
  assert.ok(!t200.includes('REAL-SECRET-KEY'));
  assert.equal(JSON.parse(t200).valid, true);
  assert.equal(JSON.parse(t200).plan, 'Pro');

  // Upstream revoked/invalid -> 403
  const r403 = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ key: 'REVOKED-KEY' }),
    }),
    {
      ...baseEnv,
      AUTH_FETCH: async () => new Response(JSON.stringify({ valid: false, error: 'revoked' }), { status: 200 }),
    },
    {}
  );
  assert.equal(r403.status, 403);
  assert.equal((await r403.json()).error, 'revoked');

  // Upstream malformed response / network failure -> 503 fail-closed
  const rBadUp = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ key: 'ANY-KEY' }),
    }),
    {
      ...baseEnv,
      AUTH_FETCH: async () => new Response(JSON.stringify({ valid: 'yes' }), { status: 200 }),
    },
    {}
  );
  assert.equal(rBadUp.status, 503);

  const rDown = await worker.fetch(
    new Request('https://audit.invalid/v1/keys/validate', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ key: 'ANY-KEY' }),
    }),
    {
      ...baseEnv,
      AUTH_FETCH: async () => { throw new Error('network down'); },
    },
    {}
  );
  assert.equal(rDown.status, 503);
}

console.log('PASS: worker security headers, 405 enforcement, metadata honesty, and authoritative delegation checks');
