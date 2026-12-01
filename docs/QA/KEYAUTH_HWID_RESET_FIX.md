# KeyAuth HWID reset — root cause and fix (2026-12-02)

**Symptom.** The admin panel reported "1-PC HWID lock reset successfully", the
key table showed `READY (UNUSED)`, but `POST /api/keyauth/client-verify` kept
answering `HWID Mismatch: this key is already used on 1 of 1 allowed PC(s)`.
A newly generated key bound normally, so the verifier itself worked.

**Where the binding lives.** `GET /Nexus-admin/api/keyauth` returns the raw
rows. Before the fix `NXR-TESTK-000010` showed:

```
hwid: null, status: "unused",
hwid_seats: "[{\"hwid\":\"NXR-3E63B78968943F112EA67ACA287FF184\",\"pc\":\"DZFBKBXQYCY8\",...}]"
```

The verifier counts seats from `hwid_seats`; the reset only cleared `hwid`,
`pc_name` and `status`.

**Worker source (Cloudflare, `thenexus-ticket-transcripts`).** `resetLicenseHwid`
in `entry.js`:

```js
UPDATE keyauth_keys_log
   SET hwid=NULL, pc_name=NULL,
       status=CASE WHEN status='active' THEN 'unused' ELSE status END,
       updated_at=?
 WHERE UPPER(license_key)=?
```

**Fix (deployed).**

```js
UPDATE keyauth_keys_log
   SET hwid=NULL, pc_name=NULL, hwid_seats='',
       status=CASE WHEN status='active' THEN 'unused' ELSE status END,
       updated_at=?
 WHERE UPPER(license_key)=?
```

Deployed with the dashboard Quick Edit editor (Cloudflare account
`67b30d55ae3e3c3424f21c8c2c1178ed`, worker
`thenexus-ticket-transcripts`, production). Active version after deploy:
`1a97a1c8` (was `d09ed85b`). Verified by GETting the script back through
`/api/v4/.../workers/scripts/thenexus-ticket-transcripts` — the deployed text
contains `hwid_seats=''`.

**Verification.**

1. Reset `NXR-TESTK-000010` from Keys History → `hwid_seats` now `""`.
2. `client-verify` with the key now returns `success: true` and a session
   token.
3. Fresh Win11 VM, `Nexus.exe` with the old key in `Nexus.ini`:
   `mapping the transport` → `transport loaded` → `key accepted` →
   `waiting for ROB RUN`; game window stub → overlay `s49db11` attached
   (`status.log` pid 2504), `--drvcheck` `\\.\NxPort ok err=0`,
   `derived_key == registry_key`, `open=1`.
4. Dashboard row: `status: active`, `pc_name: WINDEV2407EVAL`,
   `hwid: NXR-KEFFE84C83A5FC24BCE417F4E83BCC088` (seat matches).

**Side finding (I-017).** `hwid_for_key()` hashes the key string byte for
byte, so `nxr-testk-000010` and `NXR-TESTK-000010` produce different HWIDs.
The dashboard shows the key uppercase; a user re-entering the same key in a
different case looks like a new PC and needs another reset. Normalising the key
(toupper) before hashing in loader + overlay would remove that trap.
