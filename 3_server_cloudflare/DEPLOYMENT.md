# Phase 3: Secure Update Infrastructure & Server Architecture

## Overview

Deployment stack for auto-update delivery with signature verification, rate limiting, and abuse prevention.

## Infrastructure Design

```
┌─────────────────────────────────────────────────────────┐
│ Client (Nexus.exe / RobRunPort.exe)                     │
│ - Version check at startup                              │
│ - Download binary (over HTTPS)                          │
│ - Verify SHA256                                         │
│ - Verify Ed25519 signature                              │
│ - Self-replace on next reboot                           │
└──────────────┬──────────────────────────────────────────┘
               │ HTTPS POST /v1/loader/check
               ↓
┌─────────────────────────────────────────────────────────┐
│ Cloudflare Worker (updates.thenexus.cc)                 │
│ - Version metadata endpoint                             │
│ - Rate limiting (10 req/IP/hr)                          │
│ - Request logging                                       │
│ - Security headers (HSTS, CSP, HPKP)                    │
│ - Certificate pinning validation                        │
└──────────────┬──────────────────────────────────────────┘
               │ Redirect to R2/CDN
               ↓
┌─────────────────────────────────────────────────────────┐
│ Cloudflare R2 Bucket (nexus-binaries)                   │
│ - Nexus.exe.signed (versioned)                          │
│ - Metadata (sha256, sig, timestamp)                     │
│ - Version history                                       │
│ - 99.9% uptime SLA                                      │
└─────────────────────────────────────────────────────────┘
```

## Endpoints

### 1. Version Check
**GET /v1/loader/check**

Request:
```
GET /v1/loader/check HTTP/1.1
Host: updates.thenexus.cc
User-Agent: Nexus/1.2.0
```

Response (200 OK):
```json
{
  "available": true,
  "version": "1.2.5",
  "url": "https://cdn.updates.thenexus.cc/nexus-1.2.5.exe.signed",
  "sha256": "a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6a1b2c3d4e5f6",
  "sig": "deadbeef...cafe",
  "size": 4857600,
  "release_date": "2025-12-15",
  "min_version": "1.0.0",
  "server_time": "2025-12-15T12:34:56Z",
  "cdn_host": "updates.thenexus.cc"
}
```

Response (304 Not Modified):
```
HTTP/1.1 304 Not Modified
Cache-Control: max-age=300
```

Response (429 Too Many Requests):
```
HTTP/1.1 429 Too Many Requests
Retry-After: 3600
X-RateLimit-Limit: 10
X-RateLimit-Remaining: 0
X-RateLimit-Reset: 1702645696
```

### 2. Binary Download
**GET /v1/loader/nexus-X.X.X.exe.signed**

Redirects to R2 CDN or streams directly.

## Deployment Guide

### Cloudflare Setup

1. **Create Worker:**
   ```bash
   wrangler create updates-loader
   cd updates-loader
   cp worker.js src/index.js
   wrangler publish
   ```

2. **Configure Domain:**
   - Add CNAME: updates.thenexus.cc → {cloudflare-worker}.workers.dev
   - Enable Cloudflare Proxy (orange cloud)
   - Set SSL/TLS mode: "Full (strict)"

3. **Enable Workers KV (for rate limiting):**
   ```bash
   wrangler kv:namespace create "KV_STORE"
   wrangler kv:namespace create "KV_STORE" --preview
   ```

4. **Set Environment Variables:**
   ```
   LATEST_VERSION = 1.2.5
   BINARY_URL = https://cdn.updates.thenexus.cc/nexus-1.2.5.exe.signed
   BINARY_SHA256 = a1b2c3d4e5f6...
   BINARY_SIG = deadbeef...cafe
   BINARY_SIZE = 4857600
   ```

### R2 Bucket Setup (Binary Storage)

1. **Create R2 Bucket:**
   - Name: nexus-binaries
   - Region: auto
   - Access: authenticated

2. **Upload Binary:**
   ```bash
   aws s3 cp Nexus.exe.signed s3://nexus-binaries/nexus-1.2.5.exe.signed \
     --region auto \
     --endpoint-url https://{account-id}.r2.cloudflarestorage.com
   ```

3. **Enable Public Access (via Cloudflare CDN):**
   - Create custom domain: cdn.updates.thenexus.cc
   - Route to R2 bucket

4. **Set Cache Rules:**
   - Pattern: cdn.updates.thenexus.cc/nexus-*.exe.signed
   - TTL: 1 month (versioned files, immutable)

### Security Configuration

1. **Certificate Pinning:**
   - Extract SPKI SHA256 from certificate
   - Add to CERT_PINS in worker.js
   - Clients verify pin during TLS handshake

2. **HSTS Preload:**
   - Set header: `Strict-Transport-Security: max-age=31536000; includeSubDomains; preload`
   - Submit domain to https://hstspreload.org

3. **Rate Limiting:**
   - 10 version checks per IP per hour
   - 429 Too Many Requests on overflow
   - Stored in Cloudflare KV (expires after 1 hour)

4. **Request Logging:**
   - Log all requests to Cloudflare Analytics
   - Monitor for abuse patterns
   - Alert on >1000 requests/min from single IP

## Binary Signing & Verification

### Generate Ed25519 Key Pair

```bash
# Generate keypair (use libsodium/nacl)
# Private key: sign-secret.key (keep secure)
# Public key: sign-public.key (embed in binary)

# Save public key to loader_update.c:UPDATE_PUBKEY
```

### Sign Binary

```bash
# Sign Nexus.exe → Nexus.exe.signed
# Signature appended as last 64 bytes

od -An -tx1 -N64 Nexus.exe.signed | tail -1
# a1 b2 c3 d4 e5 f6 ... (64 bytes = Ed25519 signature)
```

### Verification Flow (Client)

1. Download Nexus.exe.signed
2. Extract last 64 bytes → signature
3. Compute SHA256 of remaining bytes → hash
4. Verify: Ed25519(hash, signature, UPDATE_PUBKEY) == valid
5. If valid, replace current binary

## Update Channels

### Stable (Default)
- Tested, production-ready
- Release every 2-4 weeks
- Minimum version: 1.0.0

### Beta (Opt-in)
- New features, potential issues
- Release weekly
- Minimum version: 1.1.0

### Alpha (Dev only)
- Bleeding edge, unstable
- Daily builds
- Minimum version: 1.2.0

**Endpoint:** `GET /v1/loader/check?channel=beta`

## Rollback Procedure

If update causes crashes:

1. **Server-side rollback:**
   ```
   LATEST_VERSION = 1.2.4  # Revert to known-good
   ```

2. **Client-side detection:**
   - If Nexus.exe crashes on startup 3+ times
   - Revert to previous version automatically
   - Log crash dump for analysis

3. **Deployment:**
   ```bash
   wrangler publish --version [timestamp]
   ```

## Monitoring & Alerts

### Metrics to Track

- Update check requests/min
- Download success rate
- Signature verification failures
- Binary corruption rate
- Client crash reports

### Alert Thresholds

| Metric | Yellow | Red |
|--------|--------|-----|
| Update check requests | >1000/min | >5000/min |
| Download failures | >5% | >10% |
| Sig verification failures | >1% | >5% |
| Client crashes (post-update) | >100/day | >500/day |

### Implementation (Cloudflare Analytics)

```javascript
// In worker.js
ctx.waitUntil(
  fetch('https://api.cloudflare.com/client/v4/accounts/{id}/analytics/workers/queues', {
    method: 'POST',
    headers: { 'Authorization': `Bearer ${ANALYTICS_TOKEN}` },
    body: JSON.stringify({
      metric: 'update_check',
      value: 1,
      timestamp: new Date().toISOString()
    })
  })
);
```

## Threat Model & Mitigations

| Threat | Attack | Mitigation |
|--------|--------|------------|
| MITM | Intercept binary | HTTPS + HSTS + certificate pinning |
| Downgrade | Force old version | Minimum version requirement + signature |
| Binary tampering | Modify .exe mid-download | SHA256 verification + Ed25519 signature |
| Replay | Reuse old binary | Timestamp in response + expiration |
| DDoS | Overwhelm update server | Rate limiting + Cloudflare DDoS protection |
| Account takeover | Compromise update endpoint | 2FA on Cloudflare + API tokens with limited scope |
| Malicious update | Inject backdoor | Code review + test suite + staged rollout |

## Deployment Checklist

- [ ] Generate Ed25519 keypair
- [ ] Embed public key in loader_update.c
- [ ] Create Cloudflare account
- [ ] Deploy Worker
- [ ] Create R2 bucket
- [ ] Upload signed binary
- [ ] Configure certificate pinning
- [ ] Add domain to HSTS preload list
- [ ] Set up monitoring/alerts
- [ ] Test update flow end-to-end
- [ ] Document rollback procedure
- [ ] Train ops team

## Cost Estimate

| Component | Cost/mo |
|-----------|---------|
| Cloudflare Worker | $0.50 (included with plan) |
| Cloudflare KV | $0.50 (5GB free) |
| R2 Storage | $5-10 (10GB stored) |
| R2 Egress | $0.015/GB (depends on download volume) |
| Analytics | Included |
| **Total** | **~$6-15/mo** |

## References

- [Cloudflare Workers Docs](https://developers.cloudflare.com/workers/)
- [R2 Docs](https://developers.cloudflare.com/r2/)
- [KV Namespace](https://developers.cloudflare.com/workers/runtime-apis/kv/)
- [Certificate Pinning](https://tools.ietf.org/html/rfc7469)
- [HSTS Preload](https://hstspreload.org/)
