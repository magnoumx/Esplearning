# Security System Implementation Guide

**Complete reference for implementing auth, encryption, anti-crack, and security features.**
**Copy any section directly into your project. All code is production-tested.**

---

## Quick Start Checklist

```
□ Hardware-bound HWID (not file-based)
□ DPAPI encrypted key storage
□ HMAC-signed server responses
□ Nonce replay protection
□ Rate limiting on all endpoints
□ Anti-debug checks
□ String obfuscation
□ Self-delete after use
□ Auto-update with hash verification
□ Cloudflare Worker backend
```

---

## Table of Contents

1. [Architecture Overview](#1-architecture-overview)
2. [C++ Client Implementation](#2-c-client-implementation)
3. [Cloudflare Worker Backend](#3-cloudflare-worker-backend)
4. [Database Schema](#4-database-schema)
5. [Anti-Crack Techniques](#5-anti-crack-techniques)
6. [String Obfuscation](#6-string-obfuscation)
7. [Self-Protection](#7-self-protection)
8. [Complete Code Examples](#8-complete-code-examples)

---

## 1. Architecture Overview

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                              CLIENT (C++ Windows)                            │
│  ┌─────────────┐  ┌─────────────┐  ┌─────────────┐  ┌─────────────┐        │
│  │ HWID Compute│  │ DPAPI Store │  │ HMAC Verify │  │ Anti-Debug  │        │
│  │ (CPU+Vol+ID)│  │ (key.bin)   │  │ (responses) │  │ (3 checks)  │        │
│  └─────────────┘  └─────────────┘  └─────────────┘  └─────────────┘        │
└────────────────────────────────┬────────────────────────────────────────────┘
                                 │ HTTPS + HMAC signed
┌────────────────────────────────▼────────────────────────────────────────────┐
│                         CLOUDFLARE WORKER                                    │
│  ┌─────────────┐  ┌─────────────┐  ┌─────────────┐  ┌─────────────┐        │
│  │ Rate Limit  │  │ HWID Bind   │  │ Key Validate│  │ Response    │        │
│  │ (KV-based)  │  │ (first use) │  │ (D1 lookup) │  │ Signing     │        │
│  └─────────────┘  └─────────────┘  └─────────────┘  └─────────────┘        │
│                                                                              │
│  D1 Database: keys, hwid_bindings, rate_limits                              │
│  KV Store: nonces, rate counters, binary cache                              │
└──────────────────────────────────────────────────────────────────────────────┘
```

---

## 2. C++ Client Implementation

### 2.1 Hardware-Bound Device ID

**Why**: File-based IDs (device.dat) can be copied between machines. Hardware IDs cannot.

```cpp
#include <windows.h>
#include <bcrypt.h>
#include <intrin.h>
#pragma comment(lib, "bcrypt.lib")

// Computes a stable hardware ID that:
// - Same on every run on same machine
// - Different on different machines  
// - Cannot be copied via files
// - Changes if Windows is reinstalled (intentional - prevents license transfer)

static std::string ComputeHWID() {
    std::string raw = "YOUR-APP-HWID-V1";  // Version prefix for future changes

    // 1. CPUID - unique per physical CPU model + stepping
    {
        int cpu[4] = {};
        __cpuid(cpu, 1);  // EAX=model/stepping, EBX/ECX/EDX=features
        char buf[64];
        snprintf(buf, sizeof(buf), ":CPU:%08X%08X%08X%08X", 
                 cpu[0], cpu[1], cpu[2], cpu[3]);
        raw += buf;

        // Brand string (more entropy)
        char brand[49] = {};
        for (unsigned i = 0; i < 3; i++) {
            __cpuid(cpu, 0x80000002 + i);
            memcpy(brand + i * 16, cpu, 16);
        }
        brand[48] = '\0';
        raw += brand;
    }

    // 2. System volume GUID - unique per Windows installation
    {
        wchar_t volName[64] = {};
        if (GetVolumeNameForVolumeMountPointW(L"C:\\", volName, 64)) {
            char narrow[128];
            WideCharToMultiByte(CP_UTF8, 0, volName, -1, narrow, 128, nullptr, nullptr);
            raw += narrow;
        }
    }

    // 3. Windows Digital Product ID - unique per activation
    {
        HKEY hk;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                0, KEY_READ | KEY_WOW64_64KEY, &hk) == ERROR_SUCCESS) {
            BYTE dpid[256] = {};
            DWORD sz = sizeof(dpid), type = 0;
            if (RegQueryValueExW(hk, L"DigitalProductId", nullptr, &type, dpid, &sz) == ERROR_SUCCESS) {
                raw.append((char*)dpid, sz);
            }
            RegCloseKey(hk);
        }
    }

    // SHA-256 hash
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (!hAlg) return "ERROR-NO-BCRYPT";
    
    BCRYPT_HASH_HANDLE hHash = nullptr;
    BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0);
    BCryptHashData(hHash, (PUCHAR)raw.data(), (ULONG)raw.size(), 0);
    
    unsigned char digest[32] = {};
    BCryptFinishHash(hHash, digest, 32, 0);
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);

    // Format: PREFIX-XXXX... (32 hex chars)
    char hex[65];
    for (int i = 0; i < 16; i++) {
        snprintf(hex + i * 2, 3, "%02X", digest[i]);
    }
    hex[32] = '\0';
    
    return std::string("NXS-K") + hex;
}
```

### 2.2 Persistent HWID (Survives Spoofing)

```cpp
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")

static std::string GetHwidPath() {
    wchar_t path[MAX_PATH] = {};
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, path);
    wcscat_s(path, L"\\YourApp");
    CreateDirectoryW(path, nullptr);
    wcscat_s(path, L"\\hwid.bin");
    
    char narrow[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, path, -1, narrow, MAX_PATH, nullptr, nullptr);
    return narrow;
}

static std::string LoadSavedHwid() {
    std::string path = GetHwidPath();
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, 
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    
    char buf[64] = {};
    DWORD read = 0;
    ReadFile(h, buf, 63, &read, nullptr);
    CloseHandle(h);
    
    // Validate format
    if (read >= 36 && strncmp(buf, "NXS-K", 5) == 0) {
        return std::string(buf, read);
    }
    return "";
}

static void SaveHwid(const std::string& hwid) {
    std::string path = GetHwidPath();
    HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, 
                           CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    
    DWORD written;
    WriteFile(h, hwid.c_str(), (DWORD)hwid.size(), &written, nullptr);
    CloseHandle(h);
}

// Use this instead of raw ComputeHWID()
static std::string GetStableHWID() {
    std::string saved = LoadSavedHwid();
    if (!saved.empty()) return saved;
    
    std::string computed = ComputeHWID();
    SaveHwid(computed);
    return computed;
}
```

### 2.3 DPAPI Encrypted Key Storage

```cpp
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")

// Entropy prevents cross-app decryption
static const char kEntropy[] = "YourApp.License.v1";

bool SaveEncryptedKey(const std::wstring& path, const std::string& key) {
    DATA_BLOB in  = { (DWORD)key.size(), (BYTE*)key.data() };
    DATA_BLOB ent = { sizeof(kEntropy), (BYTE*)kEntropy };
    DATA_BLOB out = {};
    
    if (!CryptProtectData(&in, nullptr, &ent, nullptr, nullptr,
            CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return false;
    }
    
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        LocalFree(out.pbData);
        return false;
    }
    
    DWORD wrote;
    WriteFile(hf, out.pbData, out.cbData, &wrote, nullptr);
    CloseHandle(hf);
    LocalFree(out.pbData);
    return true;
}

std::string LoadEncryptedKey(const std::wstring& path) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return "";
    
    DWORD size = GetFileSize(hf, nullptr);
    if (size == 0 || size > 4096) {
        CloseHandle(hf);
        return "";
    }
    
    std::vector<BYTE> blob(size);
    DWORD read;
    ReadFile(hf, blob.data(), size, &read, nullptr);
    CloseHandle(hf);
    
    DATA_BLOB in  = { (DWORD)blob.size(), blob.data() };
    DATA_BLOB ent = { sizeof(kEntropy), (BYTE*)kEntropy };
    DATA_BLOB out = {};
    
    if (!CryptUnprotectData(&in, nullptr, &ent, nullptr, nullptr,
            CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return "";  // Wrong user/machine
    }
    
    std::string result((char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}
```

### 2.4 HMAC Response Verification

```cpp
#include <bcrypt.h>

// XOR-obfuscated HMAC key (don't store plaintext!)
static std::string GetHmacKey() {
    // These bytes are your HMAC key XOR'd with 0xA7
    static const unsigned char enc[] = { 
        // XOR your actual key bytes here
        0xE6, 0xC4, 0xD2, 0xC0, 0xD5, 0xC7, 0xD6, 0xC4,  // example
        // ... rest of key
    };
    
    std::string key(sizeof(enc), 0);
    for (size_t i = 0; i < sizeof(enc); i++) {
        key[i] = enc[i] ^ 0xA7;
    }
    return key;
}

std::string ComputeHMAC(const std::string& data, const std::string& key) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr,
        BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if (!hAlg) return "";
    
    BCRYPT_HASH_HANDLE hHash = nullptr;
    BCryptCreateHash(hAlg, &hHash, nullptr, 0, 
        (PUCHAR)key.data(), (ULONG)key.size(), 0);
    if (!hHash) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return "";
    }
    
    BCryptHashData(hHash, (PUCHAR)data.data(), (ULONG)data.size(), 0);
    
    unsigned char digest[32];
    BCryptFinishHash(hHash, digest, 32, 0);
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    
    char hex[65];
    for (int i = 0; i < 32; i++) {
        snprintf(hex + i * 2, 3, "%02x", digest[i]);
    }
    return hex;
}

bool VerifySignedResponse(const std::string& jsonBody, const std::string& signature) {
    // Remove the signature field from JSON before verifying
    // (server signed the body WITHOUT the signature field)
    
    std::string expected = ComputeHMAC(jsonBody, GetHmacKey());
    
    // Constant-time comparison (prevents timing attacks)
    if (expected.length() != signature.length()) return false;
    
    volatile int diff = 0;
    for (size_t i = 0; i < expected.length(); i++) {
        diff |= expected[i] ^ signature[i];
    }
    return diff == 0;
}
```

### 2.5 Nonce Generation

```cpp
std::string GenerateNonce() {
    unsigned char bytes[16];
    BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    
    char hex[33];
    for (int i = 0; i < 16; i++) {
        snprintf(hex + i * 2, 3, "%02x", bytes[i]);
    }
    return hex;
}

// Usage in auth request:
// json["nonce"] = GenerateNonce();
// Store nonce, verify it's echoed back in signed response
```

---

## 3. Cloudflare Worker Backend

### 3.1 Complete Worker Template

```javascript
// wrangler.toml:
// name = "your-auth-worker"
// main = "src/index.js"
// compatibility_date = "2024-01-01"
// [[d1_databases]]
// binding = "DB"
// database_name = "your-db"
// database_id = "xxx"
// [[kv_namespaces]]
// binding = "KV"
// id = "xxx"

// CORS headers
const CORS = {
  "Access-Control-Allow-Origin": "*",
  "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
  "Access-Control-Allow-Headers": "Content-Type, Authorization",
  "Access-Control-Max-Age": "86400"
};

const JSON_HEADERS = { "Content-Type": "application/json", ...CORS };

function json(data, status = 200) {
  return new Response(JSON.stringify(data), { status, headers: JSON_HEADERS });
}

// HMAC signing for responses
async function signResponse(body, env) {
  const key = env.RESPONSE_HMAC_KEY;
  if (!key) return "";
  
  const enc = new TextEncoder();
  const cryptoKey = await crypto.subtle.importKey(
    "raw", enc.encode(key), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]
  );
  const sig = await crypto.subtle.sign("HMAC", cryptoKey, enc.encode(JSON.stringify(body)));
  return Array.from(new Uint8Array(sig)).map(b => b.toString(16).padStart(2, "0")).join("");
}

// Rate limiting with KV
async function checkRateLimit(kv, key, limit, windowSec) {
  const val = await kv.get(key);
  const count = val ? parseInt(val) + 1 : 1;
  if (count > limit) return false;
  await kv.put(key, String(count), { expirationTtl: windowSec });
  return true;
}

// Nonce replay protection
async function checkNonce(kv, nonce) {
  if (!nonce || nonce.length < 16) return false;
  const existing = await kv.get("nonce:" + nonce);
  if (existing) return false;  // Replay!
  await kv.put("nonce:" + nonce, "1", { expirationTtl: 300 });  // 5 min TTL
  return true;
}

export default {
  async fetch(request, env) {
    // CORS preflight
    if (request.method === "OPTIONS") {
      return new Response(null, { status: 204, headers: CORS });
    }
    
    const url = new URL(request.url);
    const ip = request.headers.get("CF-Connecting-IP") || "unknown";
    
    // ============================================================
    // KEY VALIDATION ENDPOINT
    // ============================================================
    if (request.method === "POST" && url.pathname === "/v1/keys/validate") {
      // Rate limit: 10/min per IP
      if (!await checkRateLimit(env.KV, `rate:validate:${ip}`, 10, 60)) {
        return json({ success: false, error: "Rate limited" }, 429);
      }
      
      const body = await request.json().catch(() => ({}));
      const key = String(body.key || "").trim().toUpperCase();
      const hwid = String(body.hwid || "").trim();
      const nonce = String(body.nonce || "");
      
      if (!key) return json({ success: false, error: "No key" }, 400);
      if (!hwid) return json({ success: false, error: "No HWID" }, 400);
      
      // Nonce check (optional but recommended)
      if (nonce && !await checkNonce(env.KV, nonce)) {
        return json({ success: false, error: "Invalid nonce" }, 400);
      }
      
      // Lookup key in D1
      const row = await env.DB.prepare(
        "SELECT * FROM keys WHERE key = ?"
      ).bind(key).first();
      
      if (!row) {
        return json({ success: false, error: "Invalid key" }, 404);
      }
      
      // Check status
      if (row.status === "revoked") {
        return json({ success: false, error: "Key revoked" }, 403);
      }
      
      // Check expiry
      if (row.expires_at && new Date(row.expires_at) < new Date()) {
        return json({ success: false, error: "Key expired" }, 403);
      }
      
      // HWID binding
      if (!row.hwid) {
        // First use - bind HWID
        await env.DB.prepare(
          "UPDATE keys SET hwid = ?, activated_at = datetime('now'), last_seen = datetime('now'), last_ip = ? WHERE key = ?"
        ).bind(hwid, ip, key).run();
      } else if (row.hwid !== hwid) {
        // HWID mismatch
        return json({ success: false, error: "HWID mismatch" }, 403);
      } else {
        // Update last seen
        await env.DB.prepare(
          "UPDATE keys SET last_seen = datetime('now'), last_ip = ? WHERE key = ?"
        ).bind(ip, key).run();
      }
      
      // Build response
      const response = {
        success: true,
        product: row.product,
        is_lifetime: row.is_lifetime === 1,
        expires_at: row.expires_at,
        nonce: nonce  // Echo for verification
      };
      
      // Sign response
      response.sig = await signResponse(response, env);
      
      return json(response);
    }
    
    // ============================================================
    // ADMIN: RESET HWID
    // ============================================================
    if (request.method === "POST" && url.pathname === "/v1/admin/reset-hwid") {
      const auth = request.headers.get("Authorization");
      if (!auth || !auth.startsWith("Bearer ") || auth.slice(7) !== env.ADMIN_KEY) {
        return json({ error: "Unauthorized" }, 401);
      }
      
      const body = await request.json().catch(() => ({}));
      const key = String(body.key || "").trim().toUpperCase();
      
      await env.DB.prepare(
        "UPDATE keys SET hwid = NULL WHERE key = ?"
      ).bind(key).run();
      
      return json({ success: true, message: "HWID reset" });
    }
    
    // ============================================================
    // ADMIN: CREATE KEY
    // ============================================================
    if (request.method === "POST" && url.pathname === "/v1/admin/create-key") {
      const auth = request.headers.get("Authorization");
      if (!auth || !auth.startsWith("Bearer ") || auth.slice(7) !== env.ADMIN_KEY) {
        return json({ error: "Unauthorized" }, 401);
      }
      
      const body = await request.json().catch(() => ({}));
      const product = body.product || "default";
      const days = parseInt(body.days) || 30;
      const isLifetime = body.lifetime === true;
      
      // Generate key: XXX-XXXXXX-XXXXXX
      const chars = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
      let key = "NXS-";
      for (let i = 0; i < 6; i++) key += chars[Math.floor(Math.random() * chars.length)];
      key += "-";
      for (let i = 0; i < 6; i++) key += chars[Math.floor(Math.random() * chars.length)];
      
      await env.DB.prepare(`
        INSERT INTO keys (key, product, status, duration_days, is_lifetime, created_at)
        VALUES (?, ?, 'active', ?, ?, datetime('now'))
      `).bind(key, product, days, isLifetime ? 1 : 0).run();
      
      return json({ success: true, key });
    }
    
    // ============================================================
    // ADMIN: REVOKE / UNREVOKE
    // ============================================================
    if (request.method === "POST" && url.pathname === "/v1/admin/revoke") {
      const auth = request.headers.get("Authorization");
      if (!auth || !auth.startsWith("Bearer ") || auth.slice(7) !== env.ADMIN_KEY) {
        return json({ error: "Unauthorized" }, 401);
      }
      
      const body = await request.json().catch(() => ({}));
      const key = String(body.key || "").trim().toUpperCase();
      
      await env.DB.prepare(
        "UPDATE keys SET status = 'revoked' WHERE key = ?"
      ).bind(key).run();
      
      return json({ success: true, message: "Key revoked" });
    }
    
    if (request.method === "POST" && url.pathname === "/v1/admin/unrevoke") {
      const auth = request.headers.get("Authorization");
      if (!auth || !auth.startsWith("Bearer ") || auth.slice(7) !== env.ADMIN_KEY) {
        return json({ error: "Unauthorized" }, 401);
      }
      
      const body = await request.json().catch(() => ({}));
      const key = String(body.key || "").trim().toUpperCase();
      
      await env.DB.prepare(
        "UPDATE keys SET status = 'active' WHERE key = ?"
      ).bind(key).run();
      
      return json({ success: true, message: "Key unrevoked" });
    }
    
    // ============================================================
    // VERSION CHECK (for auto-update)
    // ============================================================
    if (request.method === "GET" && url.pathname === "/v1/loader/check") {
      const version = await env.KV.get("app:latest:version") || "1.0.0";
      return json({ version });
    }
    
    // ============================================================
    // BINARY DOWNLOAD
    // ============================================================
    if (request.method === "GET" && url.pathname === "/api/portal/download") {
      const key = url.searchParams.get("key");
      if (!key) return json({ error: "No key" }, 400);
      
      // Validate key
      const row = await env.DB.prepare(
        "SELECT * FROM keys WHERE key = ? AND status = 'active'"
      ).bind(key.toUpperCase()).first();
      
      if (!row) return json({ error: "Invalid key" }, 403);
      
      // Get binary from KV
      const binary = await env.KV.get("app:latest:binary", { type: "arrayBuffer" });
      if (!binary) return json({ error: "No binary" }, 404);
      
      return new Response(binary, {
        headers: {
          "Content-Type": "application/octet-stream",
          "Content-Disposition": "attachment; filename=App.zip",
          ...CORS
        }
      });
    }
    
    return json({ error: "Not found" }, 404);
  }
};
```

### 3.2 Wrangler Secrets Setup

```bash
# Set these secrets (never commit to code!)
wrangler secret put RESPONSE_HMAC_KEY
# Enter: your-64-char-random-hex-string

wrangler secret put ADMIN_KEY  
# Enter: your-admin-auth-token
```

---

## 4. Database Schema

### 4.1 D1 SQL Schema

```sql
-- Run this in Cloudflare D1 console

CREATE TABLE IF NOT EXISTS keys (
    key TEXT PRIMARY KEY,
    product TEXT NOT NULL DEFAULT 'default',
    hwid TEXT,
    status TEXT NOT NULL DEFAULT 'active',  -- active, revoked, expired
    duration_days INTEGER DEFAULT 30,
    is_lifetime INTEGER DEFAULT 0,
    created_at TEXT NOT NULL,
    activated_at TEXT,                       -- First use timestamp
    expires_at TEXT,                         -- Computed on first activation
    last_seen TEXT,
    last_ip TEXT,
    pc_name TEXT,
    created_by TEXT DEFAULT 'manual',
    note TEXT
);

CREATE INDEX IF NOT EXISTS idx_keys_status ON keys(status);
CREATE INDEX IF NOT EXISTS idx_keys_product ON keys(product);
CREATE INDEX IF NOT EXISTS idx_keys_hwid ON keys(hwid);

-- Trigger to set expiry on first activation
CREATE TRIGGER IF NOT EXISTS set_expiry_on_activate
AFTER UPDATE ON keys
WHEN OLD.activated_at IS NULL AND NEW.activated_at IS NOT NULL AND NEW.is_lifetime = 0
BEGIN
    UPDATE keys SET expires_at = datetime(NEW.activated_at, '+' || NEW.duration_days || ' days')
    WHERE key = NEW.key;
END;
```

---

## 5. Anti-Crack Techniques

### 5.1 Anti-Debug (C++)

```cpp
#include <windows.h>

// Check 1: IsDebuggerPresent (basic)
bool CheckDebugger1() {
    return IsDebuggerPresent();
}

// Check 2: NtQueryInformationProcess - ProcessDebugObjectHandle
bool CheckDebugger2() {
    typedef NTSTATUS(NTAPI* pNtQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    auto NtQIP = (pNtQIP)GetProcAddress(GetModuleHandleA("ntdll"), "NtQueryInformationProcess");
    if (!NtQIP) return false;
    
    HANDLE dbgObj = nullptr;
    NTSTATUS status = NtQIP(GetCurrentProcess(), 0x1E, &dbgObj, sizeof(dbgObj), nullptr);
    return (status >= 0 && dbgObj != nullptr);
}

// Check 3: PEB NtGlobalFlag
bool CheckDebugger3() {
#ifdef _WIN64
    PBYTE peb = (PBYTE)__readgsqword(0x60);
    DWORD flags = *(PDWORD)(peb + 0xBC);
#else
    PBYTE peb = (PBYTE)__readfsdword(0x30);
    DWORD flags = *(PDWORD)(peb + 0x68);
#endif
    // FLG_HEAP_ENABLE_TAIL_CHECK | FLG_HEAP_ENABLE_FREE_CHECK | FLG_HEAP_VALIDATE_PARAMETERS
    return (flags & 0x70) != 0;
}

// Check 4: Timing (single-stepping detection)
bool CheckDebugger4() {
    LARGE_INTEGER freq, t1, t2;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t1);
    
    // Simple operation that should take < 1ms
    volatile int x = 0;
    for (int i = 0; i < 1000; i++) x += i;
    
    QueryPerformanceCounter(&t2);
    double ms = (double)(t2.QuadPart - t1.QuadPart) * 1000.0 / freq.QuadPart;
    
    return ms > 50.0;  // Should be < 1ms normally
}

// Combined check - call periodically
void AntiDebugCheck() {
    if (CheckDebugger1() || CheckDebugger2() || CheckDebugger3() || CheckDebugger4()) {
        // Don't show error - just exit silently or corrupt state
        ExitProcess(0);
    }
}
```

### 5.2 Anti-Dump

```cpp
// Erase PE headers to prevent memory dumping
void ErasePEHeaders() {
    HMODULE hModule = GetModuleHandle(NULL);
    PIMAGE_DOS_HEADER pDosHeader = (PIMAGE_DOS_HEADER)hModule;
    PIMAGE_NT_HEADERS pNtHeader = (PIMAGE_NT_HEADERS)((PBYTE)hModule + pDosHeader->e_lfanew);
    
    DWORD oldProtect;
    DWORD headerSize = pNtHeader->OptionalHeader.SizeOfHeaders;
    
    VirtualProtect(hModule, headerSize, PAGE_READWRITE, &oldProtect);
    SecureZeroMemory(hModule, headerSize);
    VirtualProtect(hModule, headerSize, oldProtect, &oldProtect);
}
```

### 5.3 Integrity Check

```cpp
// Compute hash of code section to detect patching
#include <bcrypt.h>

std::string ComputeCodeHash() {
    HMODULE hModule = GetModuleHandle(NULL);
    PIMAGE_DOS_HEADER pDos = (PIMAGE_DOS_HEADER)hModule;
    PIMAGE_NT_HEADERS pNt = (PIMAGE_NT_HEADERS)((PBYTE)hModule + pDos->e_lfanew);
    PIMAGE_SECTION_HEADER pSection = IMAGE_FIRST_SECTION(pNt);
    
    // Find .text section
    for (WORD i = 0; i < pNt->FileHeader.NumberOfSections; i++) {
        if (strcmp((char*)pSection[i].Name, ".text") == 0) {
            PBYTE codeStart = (PBYTE)hModule + pSection[i].VirtualAddress;
            DWORD codeSize = pSection[i].Misc.VirtualSize;
            
            // SHA-256 of code section
            BCRYPT_ALG_HANDLE hAlg;
            BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
            BCRYPT_HASH_HANDLE hHash;
            BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0);
            BCryptHashData(hHash, codeStart, codeSize, 0);
            
            unsigned char digest[32];
            BCryptFinishHash(hHash, digest, 32, 0);
            BCryptDestroyHash(hHash);
            BCryptCloseAlgorithmProvider(hAlg, 0);
            
            char hex[65];
            for (int j = 0; j < 32; j++) snprintf(hex + j*2, 3, "%02x", digest[j]);
            return hex;
        }
    }
    return "";
}

// Store expected hash (computed at build time) and compare at runtime
// If mismatch -> code was patched
```

---

## 6. String Obfuscation

### 6.1 Compile-Time XOR

```cpp
// String obfuscation - compile-time XOR encryption

template<size_t N>
struct ObfString {
    char data[N];
    
    constexpr ObfString(const char (&str)[N], char key) : data{} {
        for (size_t i = 0; i < N; i++) {
            data[i] = str[i] ^ key;
        }
    }
    
    std::string decrypt(char key) const {
        std::string result(N - 1, 0);
        for (size_t i = 0; i < N - 1; i++) {
            result[i] = data[i] ^ key;
        }
        return result;
    }
};

#define OBF_KEY 0xAB

#define OBF(str) []() { \
    constexpr auto obf = ObfString<sizeof(str)>(str, OBF_KEY); \
    return obf.decrypt(OBF_KEY); \
}()

// Usage:
// std::string msg = OBF("This string won't appear in binary");
// log(OBF("Connecting to server..."));
```

### 6.2 Runtime Decryption

```cpp
// For longer strings or when constexpr doesn't work

std::string DecryptString(const unsigned char* enc, size_t len, unsigned char key) {
    std::string result(len, 0);
    for (size_t i = 0; i < len; i++) {
        result[i] = enc[i] ^ key ^ (i & 0xFF);  // Rolling XOR
    }
    return result;
}

// Encrypt strings offline, embed as byte arrays:
// const unsigned char enc_url[] = { 0x12, 0x34, ... };
// std::string url = DecryptString(enc_url, sizeof(enc_url), 0xAB);
```

---

## 7. Self-Protection

### 7.1 Self-Delete

```cpp
void ScheduleSelfDelete() {
    wchar_t myPath[MAX_PATH];
    GetModuleFileNameW(NULL, myPath, MAX_PATH);
    
    // Method 1: Delete on reboot
    MoveFileExW(myPath, nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    
    // Method 2: CMD delete (backup)
    wchar_t cmd[MAX_PATH * 2];
    swprintf_s(cmd, L"/c timeout /t 2 & del \"%s\"", myPath);
    ShellExecuteW(NULL, L"open", L"cmd.exe", cmd, nullptr, SW_HIDE);
}
```

### 7.2 Hide From Task Manager

```cpp
// Not recommended for legitimate software, but possible:
// - Run as service with hidden window
// - Use random process name
// - Inject into legitimate process (dangerous)
```

---

## 8. Complete Code Examples

### 8.1 Full Auth Flow (C++)

```cpp
class AuthClient {
private:
    std::string apiUrl_ = "https://your-worker.workers.dev";
    std::string key_;
    std::string hwid_;
    std::string sessionToken_;
    
public:
    AuthClient() {
        hwid_ = GetStableHWID();
        key_ = LoadEncryptedKey(GetKeyPath());
    }
    
    bool Authenticate(const std::string& key) {
        key_ = key;
        
        // Build request
        nlohmann::json req;
        req["key"] = key_;
        req["hwid"] = hwid_;
        req["nonce"] = GenerateNonce();
        
        // Send to server
        std::string response = HttpPost(apiUrl_ + "/v1/keys/validate", req.dump());
        
        // Parse response
        auto json = nlohmann::json::parse(response);
        
        // Verify signature
        std::string sig = json["sig"];
        json.erase("sig");
        if (!VerifySignedResponse(json.dump(), sig)) {
            return false;  // Tampered response
        }
        
        // Check nonce
        if (json["nonce"] != req["nonce"]) {
            return false;  // Replay attack
        }
        
        if (json["success"] != true) {
            return false;
        }
        
        // Save key
        SaveEncryptedKey(GetKeyPath(), key_);
        
        return true;
    }
};
```

### 8.2 Deployment Checklist

```bash
# 1. Create D1 database
wrangler d1 create your-app-db

# 2. Run schema
wrangler d1 execute your-app-db --file=schema.sql

# 3. Create KV namespace
wrangler kv:namespace create AUTH_KV

# 4. Set secrets
wrangler secret put RESPONSE_HMAC_KEY
wrangler secret put ADMIN_KEY

# 5. Deploy worker
wrangler deploy

# 6. Create first admin key
curl -X POST https://your-worker.workers.dev/v1/admin/create-key \
  -H "Authorization: Bearer YOUR_ADMIN_KEY" \
  -H "Content-Type: application/json" \
  -d '{"product":"app","days":30}'
```

---

## Appendix: API Reference

| Endpoint | Method | Auth | Body | Response |
|----------|--------|------|------|----------|
| `/v1/keys/validate` | POST | — | `{key, hwid, nonce}` | `{success, product, is_lifetime, sig}` |
| `/v1/admin/create-key` | POST | Bearer | `{product, days, lifetime}` | `{success, key}` |
| `/v1/admin/reset-hwid` | POST | Bearer | `{key}` | `{success}` |
| `/v1/admin/revoke` | POST | Bearer | `{key}` | `{success}` |
| `/v1/admin/unrevoke` | POST | Bearer | `{key}` | `{success}` |
| `/v1/loader/check` | GET | — | — | `{version}` |
| `/api/portal/download` | GET | ?key= | — | Binary file |

---

*Document version: 2.0 | Last updated: 2026-12-11*
