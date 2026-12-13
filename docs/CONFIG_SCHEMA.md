# Nexus Configuration Schema, Storage & Privacy Boundary

This document records the authoritative schema, bounds, migration rules, corruption-recovery behavior, and data-separation boundaries for Nexus configuration and appearance storage.

## 1. Core Settings Schema (`BR_Config` / `CoreRR.cfg`)

- **Source of truth:** `BR_SETTINGS(X)` in [menu_bridge.h](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/2_src_port/menu_bridge.h) and clamping/master-propagation logic in [config_table.c](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/2_src_port/config_table.c).
- **Schema version:** `BR_VERSION` (currently `17`), written as `cfg_version=17` at the top of `CoreRR.cfg`.
- **Bounds & defaults:** Every integer setting declares `(field, default, minimum, maximum)` in `BR_SETTINGS`. `br_config_set()` clamps every inbound value to `[minimum, maximum]` before storing it and rejects unknown keys (`return 0`).
- **2026-12-13 visual defaults:** `max_distance=35000` (350 m) is the single ESP range for players, skeletons, names, weapons, loot and vehicles. `show_skeleton=1`, `skel_joints=0`, `show_health=1`, `health_style=0`, `weapon_icon_size=22`, `vehicle_icon_size=56`, `vehicle_icon_falloff=35`, `vehicle_range=15000` is retained only for schema compatibility and is ignored by the renderer.
- **Reset:** `br_config_reset_defaults()` applies every `BR_SETTINGS` default; the Settings menu exposes it as **Reset defaults**. **Copy config** / **Paste config** move a JSON object of numeric keys through the clipboard and `set:` bridge commands.
- **Color palette:** `BR_COLOR_COUNT` (`21`) RGB triplets (`0..255` per channel).
- **Thread safety (`I-050`):**
  - Initial publication uses `InitOnceExecuteOnce` (`APP-005`).
  - Runtime mutations (`set`, `col`, `act:load`, hotkeys) and multi-field reads (`build_state_json`, `br_config_save`) synchronize on `g_br_lock` via `br_config_lock_shared/exclusive` and `br_config_snapshot()`.
- **Durability (`APP-009` / `APP-010`):**
  - `cfg_save_at()` writes to an exclusively created sibling temp file (`%ls.%lu.%lu.tmp`, mode `"wx"`) keyed by PID and an atomic serial, verifies `ferror()` and `fclose() == 0`, and swaps atomically with `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.
  - Failed saves delete the temp file and leave the previous `CoreRR.cfg` intact.
- **Migration & corruption recovery:**
  - Explicit mismatched `cfg_version` files are rejected as a whole so stale gating fields cannot leave controls dead; the app falls back cleanly to safe defaults.
  - Unversioned legacy files migrate `aa_visible` → `aa_los_on` and `aa_head` → `aa_bone`, and `cfg_normalize_masters()` ensures enabled child toggles are not silently gated off by an uninitialized master switch.

## 2. Encrypted Local Storage (`rr_config_crypt.c`, `APP-011`)

- **Format Version 2 (default write format):**
  ```
  [1 byte]    Format version = 0x02
  [2 bytes]   Little-endian uint16_t wrapped_key_len (1..4096)
  [w bytes]   Windows DPAPI-protected 32-byte random DEK
              (CryptProtectData, CRYPTPROTECT_UI_FORBIDDEN, entropy "nexus_config_dpapi_v2")
  [12 bytes]  Random AES-GCM nonce (BCryptGenRandom)
  [n bytes]   AES-256-GCM ciphertext (n <= 65536; AAD = [version | wlen | wrapped_key])
  [16 bytes]  AES-256-GCM authentication tag
  [4 bytes]   CRC32 of plaintext
  ```
- **Confidentiality & key hygiene:** Each save generates a fresh random 256-bit DEK and 96-bit nonce. Sensitive key buffers and temporary decryption buffers are wiped with `SecureZeroMemory` before release.
- **Legacy Version 1 migration:** `config_decrypt_from_file()` still reads legacy `0x01` files for backward compatibility. The next save automatically upgrades the file to DPAPI-protected format version 2.
- **Corruption & bounds rejection:** Rejects truncated streams, oversized payloads (`> 65536` bytes), undersized caller buffers (without writing to caller memory), modified header/wrapped-key/nonce/ciphertext/tag/CRC bytes, and trailing appended bytes.
- **Verification:** [test_config_validation.py](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/tools/test_config_validation.py) (21 checks) and [test_config_close_failure.py](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/tools/test_config_close_failure.py) (11 checks).

## 3. Shareable Appearance Codes (`NXA1.*`) — Strict Privacy Separation

- **Where implemented:** Classic menu [menu_v2.html](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/2_src_port/menu_v2.html) and standalone studio [appearance.js](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/design-preview/appearance.js).
- **Format:** `NXA1.<base64url(UTF-8 JSON)>` with a strict field whitelist (`version`, `bg`, `opacity`, `scale`, `motion`, `accent` in Classic menu; presentation/layout tokens in the standalone studio).
- **Explicitly excluded & rejected on import:** Credentials, license keys, session tokens (`sessionToken`), device/hardware identifiers (`deviceId`, `hwid`), and gameplay/control flags (`enabled`, etc.). Any unknown or out-of-range field causes decoding to throw and reject the import without mutating active preferences.
- **Export paths:** Clipboard copy plus direct verified file download (`nexus-appearance.json`) for environments where `navigator.clipboard` is restricted.
- **Verification:** [test_classic_menu.mjs](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/tools/test_classic_menu.mjs) and [test_appearance_profiles.mjs](file:///C:/Users/hgjk/Downloads/podkladka/podkladka/tools/test_appearance_profiles.mjs).
