# Cloudflare Worker -- Auth API Specification

## Overview

The Nexus loader authenticates via a Cloudflare Worker at `api.thenexus.cc`.
The existing `tickets.thenexus.cc` handles support tickets; this is the product API.

## Endpoints

### POST /v1/auth/login

Activate a licence key and bind it to a machine.

**Request:**
```json
{
  "key": "NEXUS-ABCDE-FGHIJ-KLMNO-PQRST",
  "hwid": "sha256_composite_of_machine_identifiers",
  "product": "spoofer",
  "version": "1.4.1",
  "os": "Windows 11 24H2"
}
```

**Success (200):**
```json
{
  "ok": true,
  "session": {
    "token": "eyJ...",
    "user": {
      "id": "usr_abc123",
      "displayName": "Customer",
      "plan": "lifetime"
    },
    "expiresAt": 1735689600,
    "keyHint": "NEXUS-*****-*****-*****-PQRST"
  },
  "payload": {
    "url": "https://cdn.thenexus.cc/payloads/spoofer/v1.4.1/FltMgrRes.enc",
    "hash": "sha256:abc123...",
    "key_hint": "first_16_bytes_of_session_token"
  }
}
```

**Errors:**
| HTTP | Error Code | Message |
|---|---|---|
| 400 | `invalid_key` | Key format is invalid |
| 401 | `unknown_key` | Key not found |
| 401 | `key_expired` | Licence expired |
| 401 | `key_revoked` | Key has been revoked |
| 403 | `device_limit` | Key is bound to a different machine |
| 429 | `rate_limited` | Too many attempts, retry after N seconds |
| 500 | `server_error` | Internal error |

### POST /v1/auth/resume

Resume a saved session (token refresh).

**Request:**
```json
{
  "token": "eyJ...",
  "hwid": "sha256_composite"
}
```

**Success (200):** Same as login response.
**Errors:** 401 `expired`, 403 `device_mismatch`.

### POST /v1/auth/logout

Invalidate the session token.

**Request:**
```json
{
  "token": "eyJ..."
}
```

**Success (200):** `{ "ok": true }`

### GET /v1/status

Health check, no auth required.

**Response:**
```json
{
  "ok": true,
  "version": "1.0.0",
  "products": ["spoofer", "robrun"],
  "maintenance": false
}
```

## Admin Endpoints (require admin token)

### POST /v1/admin/keys/generate
```json
{
  "plan": "lifetime",
  "count": 5,
  "note": "batch for Discord giveaway"
}
```
Returns array of generated keys.

### POST /v1/admin/keys/revoke
```json
{ "key": "NEXUS-XXXXX-..." }
```

### POST /v1/admin/keys/reset-hwid
```json
{ "key": "NEXUS-XXXXX-..." }
```
Clears the bound HWID so the key can be used on a new machine.

## KV Store Schema

Using Cloudflare Workers KV:

```
Namespace: NEXUS_KEYS

key:<KEY> -> {
  "user_id": "usr_abc123",
  "plan": "lifetime",          // trial | monthly | lifetime
  "hwid": "sha256:...",        // bound on first activation, null before
  "created_at": 1733836800,
  "activated_at": 1733836800,
  "expires_at": 0,             // 0 = never (lifetime)
  "revoked": false,
  "note": "Discord giveaway"
}

session:<TOKEN> -> {
  "key": "NEXUS-XXXXX-...",
  "user_id": "usr_abc123",
  "hwid": "sha256:...",
  "created_at": 1733836800,
  "expires_at": 1733923200     // 24h session
}
```

## HWID Composite

The loader computes a machine composite hash:
```
input = disk_serial + "|" + smbios_uuid + "|" + baseboard_serial + "|" + mac_primary
hwid = SHA256(input).hex()
```

This is sent as `hwid` in every request. The server compares it against the bound value.

**Important:** The composite uses the REAL hardware IDs (before spoofing), so the same
physical machine always produces the same hash regardless of spoof state. This prevents
key sharing between machines.

## Security

- HTTPS only (Cloudflare enforces)
- Rate limiting: 10 attempts per IP per minute
- Key format validation before KV lookup
- Admin endpoints require `Authorization: Bearer <admin_token>`
- Session tokens are JWT with 24h expiry
- HWID binding is one-way: once bound, only admin can reset
