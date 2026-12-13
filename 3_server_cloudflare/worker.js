/**
 * Cloudflare Worker - NEXUS v1.2.0 Update & Key Validation
 * 
 * Deploy to: https://tickets.thenexus.cc
 * 
 * Endpoints:
 * - GET  /v1/loader/check           → Version check + download URLs
 * - GET  /nexus-robrunport-latest.exe → RobRunPort binary download
 * - GET  /nexus-1.2.0.exe           → Nexus binary download
 * - POST /v1/keys/validate          → Validate key (optional)
 * - GET  /health                    → Health check
 */

// NEXUS v1.2.0 Update Configuration
const UPDATE_CONFIG = {
  version: '1.2.0',
  releaseDate: '2026-12-02',
  nexusUrl: 'https://nexus-updater.om466202.workers.dev/nexus-1.2.0.exe',
  robrunportUrl: 'https://nexus-updater.om466202.workers.dev/nexus-robrunport-1.2.0.exe',
  driverUrl: 'https://nexus-updater.om466202.workers.dev/nexus-driver-1.2.0.sys',
  nexusHash: 'SHA256_HASH_PLACEHOLDER',
  robrunportHash: 'SHA256_HASH_PLACEHOLDER',
  driverHash: 'SHA256_HASH_PLACEHOLDER',
  nexusSignature: 'ED25519_SIG_PLACEHOLDER',
  robrunportSignature: 'ED25519_SIG_PLACEHOLDER',
  changelog: [
    'Key management system v1.2.0',
    'HWID spoof detection with auto-ban',
    '24-hour reset cooldown enforcement',
    'Comprehensive error messages',
    'Channel-based key panel for Discord bot',
  ],
};

// Rate limiting: max 10 checks per IP per hour
const RATE_LIMIT_WINDOW = 3600;  // 1 hour
const RATE_LIMIT_MAX = 10;

// Ed25519 public key for signature verification
const NEXUS_PUBLIC_KEY = '7ddaa134ffc0376360d06b33698264e271efd35eb061148a534b31b7e7be3aa8';


/* ---------- Rate limiting (APP-003 / APP-004) ----------
 * Binding: wrangler.toml binds RATE_LIMIT_KV; this code must read that name
 *   (the old code read env.AUTH_KV, which is not bound, so the limiter never
 *   ran).
 * Window: fixed, not sliding. The window index is part of the KV key
 *   (`rate_limit:<ip>:<windowIndex>`), so a TTL renewal inside a window
 *   cannot extend the window, and every window starts from zero. TTL is 2x
 *   the window, so a key can never expire mid-window and reset the count.
 * Concurrency: a synchronous per-isolate counter is incremented before any
 *   await, so concurrent requests inside one isolate cannot read the same KV
 *   count and overwrite each other's increment (the old get/put race). The
 *   KV value is written through after every request, accepted or denied, so
 *   other isolates see the total attempt count. Cross-isolate counts remain
 *   approximate because Workers KV is eventually consistent; exact global
 *   enforcement needs the Cloudflare Rate Limiting binding or a Durable
 *   Object - a documented trade-off, not an unnoticed gap.
 * Missing binding: logged and skipped (fail-open) so version/download
 *   endpoints stay reachable; key validation denies every request
 *   independently of the limiter. */
const RATE_LIMIT_TTL_MULTIPLIER = 2;
const rateLimitLocal = new Map(); // "<ip>:<window>" -> { base, pending }

function rateLimitRemainingSeconds(nowSeconds) {
  const elapsed = nowSeconds % RATE_LIMIT_WINDOW;
  return elapsed ? RATE_LIMIT_WINDOW - elapsed : RATE_LIMIT_WINDOW;
}

/* Returns a 429 Response when the client IP exceeded the window budget, or
 * null when the request may proceed. */
async function checkRateLimit(env, clientIP) {
  const kv = env.RATE_LIMIT_KV;
  if (!kv) {
    console.warn(`[RateLimit] RATE_LIMIT_KV binding missing; limiter disabled for ${clientIP}`);
    return null;
  }
  const nowSeconds = Math.floor(Date.now() / 1000);
  const window = Math.floor(nowSeconds / RATE_LIMIT_WINDOW);
  const kvKey = `rate_limit:${clientIP}:${window}`;
  const localKey = `${clientIP}:${window}`;

  let entry = rateLimitLocal.get(localKey);
  if (!entry) {
    entry = { base: null, pending: 0 };
    rateLimitLocal.set(localKey, entry);
    // Bound the map: drop every other window's entries when it grows.
    if (rateLimitLocal.size > 4096) {
      for (const key of rateLimitLocal.keys()) {
        if (Number(key.slice(key.lastIndexOf(':') + 1)) !== window) {
          rateLimitLocal.delete(key);
        }
      }
    }
  }
  entry.pending += 1; // synchronous, before any await

  // A KV outage must not take the endpoints down: degrade to local-only
  // counting (base stays null -> reads as 0) and keep serving requests.
  if (entry.base === null) {
    try {
      const stored = await kv.get(kvKey);
      const parsed = stored === null ? 0 : parseInt(stored, 10);
      entry.base = Number.isFinite(parsed) && parsed >= 0 ? parsed : 0;
    } catch (e) {
      console.warn(`[RateLimit] KV read failed for ${clientIP}: ${e.message}`);
    }
  }

  const count = (entry.base || 0) + entry.pending;
  try {
    await kv.put(kvKey, String(count), {
      expirationTtl: RATE_LIMIT_WINDOW * RATE_LIMIT_TTL_MULTIPLIER,
    });
  } catch (e) {
    console.warn(`[RateLimit] KV write failed for ${clientIP}: ${e.message}`);
  }

  if (count > RATE_LIMIT_MAX) {
    const retryAfter = rateLimitRemainingSeconds(nowSeconds);
    return new Response(
      JSON.stringify({
        error: 'Rate limit exceeded',
        message: `Max ${RATE_LIMIT_MAX} requests per hour`,
        retryAfter,
      }),
      {
        status: 429,
        headers: {
          'Content-Type': 'application/json',
          'Retry-After': String(retryAfter),
        },
      }
    );
  }
  return null;
}

/**
 * Main request handler
 */
export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    const clientIP = request.headers.get('cf-connecting-ip') || 'unknown';
    const path = url.pathname;
    
    // Log request
    console.log(`[${new Date().toISOString()}] ${request.method} ${path} from ${clientIP}`);

    // Health check
    if (path === '/health' || path === '/') {
      return new Response(JSON.stringify({ status: 'ok', version: '1.2.0' }), {
        status: 200,
        headers: { 'Content-Type': 'application/json' },
      });
    }

    // Version check endpoint
    if (path === '/v1/loader/check' && request.method === 'GET') {
      return handleVersionCheck(clientIP, env);
    }

    // RobRunPort download
    if (path === '/nexus-robrunport-latest.exe' || path === '/nexus-robrunport-1.2.0.exe') {
      return handleRobRunPortDownload(request, clientIP, env);
    }

    // Nexus download
    if (path === '/nexus-1.2.0.exe' || path === '/nexus-latest.exe') {
      return handleNexusDownload(request, clientIP, env);
    }

    // Driver download
    if (path === '/nexus-driver-1.2.0.sys') {
      return handleDriverDownload(request, clientIP, env);
    }

    // Key validation endpoint
    if (path === '/v1/keys/validate' && request.method === 'POST') {
      return handleKeyValidation(request, clientIP, env);
    }

    // ========== ICON PACK ==========
    if (path === '/api/assets/icons/manifest') {
      if (request.method !== 'GET' && request.method !== 'HEAD') {
        return jsonResponse({ error: 'Method not allowed' }, 405, { Allow: 'GET, HEAD' });
      }
      return handleIconManifest(request, env);
    }
    if (path.startsWith('/api/assets/icons/pack/')) {
      if (request.method !== 'GET' && request.method !== 'HEAD') {
        return jsonResponse({ error: 'Method not allowed' }, 405, { Allow: 'GET, HEAD' });
      }
      return handleIconPack(request, env, path.slice('/api/assets/icons/pack/'.length));
    }
    if (path === '/api/admin/assets/icons') {
      if (request.method !== 'POST') {
        return jsonResponse({ error: 'Method not allowed' }, 405, { Allow: 'POST' });
      }
      return handleIconUpload(request, env, url);
    }
    // ========== END ICON PACK ==========

    // 404
    return new Response(JSON.stringify({ error: 'Not found', version: '1.2.0' }), {
      status: 404,
      headers: { 'Content-Type': 'application/json' },
    });
  },
};

/* ---------- icon pack ----------
 * Content-addressed assets. The manifest is small and mutable; each zip is
 * stored under its SHA-256 and never rewritten, so the CDN can cache it for a
 * year. AUTH_KV is the live helper binding; KEYS_KV is the updater fallback.
 */
function iconKv(env) {
  return env.AUTH_KV || env.KEYS_KV || null;
}

async function handleIconManifest(request, env) {
  const kv = iconKv(env);
  if (!kv) return jsonResponse({ error: 'asset storage unavailable' }, 503);
  const body = await kv.get('assets:icons:manifest');
  if (!body) return jsonResponse({ error: 'icon pack not published' }, 404);
  return new Response(body, {
    status: 200,
    headers: {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'public, max-age=60',
      ...SECURITY_HEADERS,
    },
  });
}

async function handleIconPack(request, env, leaf) {
  const kv = iconKv(env);
  if (!kv) return jsonResponse({ error: 'asset storage unavailable' }, 503);
  const name = String(leaf || '').replace(/[^a-f0-9.]/gi, '');
  const match = /^([a-f0-9]{64})\.zip$/i.exec(name);
  if (!match) return jsonResponse({ error: 'bad pack name' }, 400);
  const sha = match[1].toLowerCase();
  const body = await kv.get(`assets:icons:pack:${sha}`, { type: 'arrayBuffer' });
  if (!body) return jsonResponse({ error: 'pack not found' }, 404);
  const headers = {
    'Content-Type': 'application/zip',
    'Content-Length': String(body.byteLength),
    'Cache-Control': 'public, max-age=31536000, immutable',
    'X-File-SHA256': sha,
    'X-Content-Type-Options': 'nosniff',
    'ETag': `"${sha}"`,
  };
  return request.method === 'HEAD' ? new Response(null, { status: 200, headers })
                                    : new Response(body, { status: 200, headers });
}

async function handleIconUpload(request, env, url) {
  const expected = env.ADMIN_SECRET || ADMIN_SECRET;
  const auth = request.headers.get('Authorization') || '';
  if (!expected || auth !== `Bearer ${expected}`) {
    return jsonResponse({ error: 'Unauthorized' }, 401);
  }
  const kv = iconKv(env);
  if (!kv) return jsonResponse({ error: 'asset storage unavailable' }, 503);
  const bytes = await request.arrayBuffer();
  if (!bytes || bytes.byteLength < 1024) return jsonResponse({ error: 'invalid zip' }, 400);
  if (bytes.byteLength > 24 * 1024 * 1024) return jsonResponse({ error: 'zip too large' }, 413);
  const digest = [...new Uint8Array(await crypto.subtle.digest('SHA-256', bytes))]
    .map((b) => b.toString(16).padStart(2, '0')).join('');
  const version = String(url.searchParams.get('version') || '').replace(/[^0-9A-Za-z._-]/g, '') ||
    new Date().toISOString().replace(/[-:TZ.]/g, '').slice(0, 14);
  const count = Number(url.searchParams.get('count') || 0) || 0;
  const manifest = {
    schema: 1,
    product: 'robrun',
    pack: 'robrun-icons',
    version,
    sha256: digest,
    size: bytes.byteLength,
    count,
    min_loader: '1.5.0',
    zip: `/api/assets/icons/pack/${digest}.zip`,
    created: new Date().toISOString(),
    sig: String(url.searchParams.get('sig') || ''),
  };
  await kv.put(`assets:icons:pack:${digest}`, bytes);
  await kv.put('assets:icons:manifest', JSON.stringify(manifest));
  return jsonResponse({ ok: true, ...manifest }, 200, { 'Cache-Control': 'no-store' });
}

/**
 * Handle /v1/loader/check - Return version metadata
 */
async function handleVersionCheck(clientIP, env) {
  // Rate limiting: shared helper (fixed window, correct binding).
  const limited = await checkRateLimit(env, clientIP);
  if (limited) return limited;

  const response = {
    version: UPDATE_CONFIG.version,
    releaseDate: UPDATE_CONFIG.releaseDate,
    binaries: {
      nexus: {
        url: UPDATE_CONFIG.nexusUrl,
        hash: UPDATE_CONFIG.nexusHash,
        signature: UPDATE_CONFIG.nexusSignature,
        name: 'Nexus.exe',
        size: '7.6 MB',
      },
      robrunport: {
        url: UPDATE_CONFIG.robrunportUrl,
        hash: UPDATE_CONFIG.robrunportHash,
        signature: UPDATE_CONFIG.robrunportSignature,
        name: 'RobRunPort.exe',
        size: '4.7 MB',
      },
      driver: {
        url: UPDATE_CONFIG.driverUrl,
        hash: UPDATE_CONFIG.driverHash,
        signature: UPDATE_CONFIG.driverSignature,
        name: 'driver.sys',
        size: '20 KB',
      },
    },
    changelog: UPDATE_CONFIG.changelog,
    keyManagement: {
      enabled: true,
      features: [
        'HWID tracking and spoof detection',
        '24-hour reset cooldown',
        'Automatic ban on HWID mismatch',
        'Key expiration support',
        'Admin key management commands',
      ],
    },
  };

  return new Response(JSON.stringify(response), {
    status: 200,
    headers: {
      'Content-Type': 'application/json',
      'Cache-Control': 'max-age=300', // 5 min cache
    },
  });
}

/**
 * Handle RobRunPort download
 */
async function handleRobRunPortDownload(request, clientIP, env) {
  console.log(`[Download] RobRunPort requested from ${clientIP}`);
  const limited = await checkRateLimit(env, clientIP);
  if (limited) return limited;

  // Redirect to actual binary (or return from R2 if available)
  return new Response(null, {
    status: 302,
    headers: {
      'Location': UPDATE_CONFIG.robrunportUrl,
      'Cache-Control': 'no-cache',
    },
  });
}

/**
 * Handle Nexus download
 */
async function handleNexusDownload(request, clientIP, env) {
  console.log(`[Download] Nexus requested from ${clientIP}`);
  const limited = await checkRateLimit(env, clientIP);
  if (limited) return limited;

  return new Response(null, {
    status: 302,
    headers: {
      'Location': UPDATE_CONFIG.nexusUrl,
      'Cache-Control': 'no-cache',
    },
  });
}

/**
 * Handle Driver download
 */
async function handleDriverDownload(request, clientIP, env) {
  console.log(`[Download] Driver requested from ${clientIP}`);
  const limited = await checkRateLimit(env, clientIP);
  if (limited) return limited;

  return new Response(null, {
    status: 302,
    headers: {
      'Location': UPDATE_CONFIG.driverUrl,
      'Cache-Control': 'no-cache',
    },
  });
}

/**
 * Handle POST /v1/keys/validate - Key validation endpoint
 */
async function handleKeyValidation(request, clientIP, env) {
  // No authoritative validation service is connected to this worker.
  const limited = await checkRateLimit(env, clientIP);
  if (limited) return limited;
  // Deny validation without reading or reflecting submitted credentials.
  return new Response(JSON.stringify({
    valid: false,
    error: 'validation_unavailable',
    message: 'License validation is unavailable. Contact support.',
  }), {
    status: 503,
    headers: {
      'Content-Type': 'application/json',
      'Cache-Control': 'no-store',
    },
  });
}
