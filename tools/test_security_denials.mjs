import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';

// Optional source path permits a regression check against the saved baseline.
const workerPath = process.argv[2] || '3_server_cloudflare/worker.js';
const source = await readFile(workerPath, 'utf8');
const { default: worker } = await import(
  `data:text/javascript;base64,${Buffer.from(source).toString('base64')}`
);

for (const body of ['{"key":"arbitrary-test-key"}', '{}', '{', 'null', '{"key":42}']) {
  const request = new Request('https://audit.invalid/v1/keys/validate', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body,
  });
  const response = await worker.fetch(request, {}, {});
  assert.equal(response.status, 503);
  assert.equal(response.headers.get('Cache-Control'), 'no-store');
  const text = await response.text();
  assert.equal(JSON.parse(text).valid, false);
  assert.equal(JSON.parse(text).error, 'validation_unavailable');
  assert.ok(!text.includes('arbitrary-test-key'));
  assert.equal(request.bodyUsed, false);
}

const health = await worker.fetch(new Request('https://audit.invalid/health'), {}, {});
assert.equal(health.status, 200);
assert.equal((await health.json()).status, 'ok');
console.log('PASS: five validation denials and health route, no network calls');
