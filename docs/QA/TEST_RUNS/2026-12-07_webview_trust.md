# APP-007 WebView boundary and configuration validation

This unit repairs the generic standalone WebView trust boundary and adds legacy preference-storage validation. External services, application persistence, game data, and cleaner operations remain offline test doubles in the UI harness. No game, driver, mapper, injection, or anti-cheat operation was performed. Stage 02 and the release remain incomplete.

## Reproduction and correction

The saved host dispatches messages without reading WebMessageReceivedEventArgs.Source. The expanded native regression sends a harmless command to a test-double recipient. Seventeen cases that should be denied dispatch on the baseline, producing exit 1. No remote page or network connection is used to reproduce the issue.

The corrected host restricts the bridge to the exact selected local resource document. Incoming message sources are checked before parsing or dispatch. Outgoing messages require the WebView's current source to match the selected document. Top-level navigation is checked against that same identity, frame navigation is canceled, and new windows are handled outside the embedded bridge. Existing product links have a fixed HTTPS allowlist; other popup targets are suppressed. Unneeded host objects and script dialogs are disabled. Security event-registration/settings errors prevent initial navigation. This follows the source validation and navigation-boundary guidance in [Microsoft's WebView2 security documentation](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/security).

The policy allows fragments used by menu tabs while retaining path and query identity. It rejects other directories, similar filename prefixes, network authorities, missing sources, relative sources, control characters, and unexpected schemes. File paths are converted with UrlCreateFromPathW rather than concatenated into URLs. [Microsoft path-to-URL documentation](https://learn.microsoft.com/en-us/windows/win32/api/shlwapi/nf-shlwapi-urlcreatefrompathw).

A first policy attempt failed the raw/percent-encoded Arabic equivalence check. A local diagnostic showed that CreateUri returned different code units for raw UTF-16 and escaped UTF-8 file paths; toggling its normalization flags did not make these fixtures equal on this PC. The final helper strictly converts raw Unicode to percent-encoded UTF-8 before passing it to the Windows canonicalizer, preserving reserved ASCII delimiters and existing escapes. The equivalence regression now passes. This records observed runtime behavior rather than assuming every URI API has Chromium's encoding behavior. [CreateUri documentation](https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/platform-apis/ms775098%28v%3Dvs.85%29).

Generated-page write/open/close failures leave no trusted source and surface the existing native error/retry UI. The unchecked about:blank fallback was removed because it cannot satisfy this policy. File-open errors retain the CRT's actual Windows error where available. A writable executable directory remains a requirement of this existing extraction design; migrating resource storage to a suitable per-user location remains separate work.

## Verification

| Check | Result and scope |
|---|---|
| Saved-host negative-message regression | Expected exit 1; 17 denied cases actually dispatched |
| Corrected native policy | Exit 0; 21 checks including trusted fragments, hostile/missing sources, encoded delimiters, Unicode equivalence, and exact link allowlist |
| Real login and settings | Both passed startup/reopen, blocked about:blank navigation with the trusted document preserved, reload, late greeting, resize, recovery, actual test-browser crash, F5, and shutdown |
| Reserved filename characters | Login runs passed from an executable directory containing spaces, #, and % |
| Inbound/outbound text | ASCII, Arabic/emoji, malformed UTF-16 rejection, and actual login DOM text checks passed |
| HTML write failure | An owned empty directory blocked NxLogin.html creation; native failure and no bridge were observed; removing the fixture and pressing F5 recovered the page |
| Pending environment callbacks | Ten prior generation/retry regression checks passed with the new policy |
| Native adjacent regressions | Outbound encoding, queue dispatch, thread lifecycle, initialization, clock boundaries, and COM callback tests passed |

Normal UI runs use the real host, HTML resources, configuration table, and message signer. The crash test terminates only the test's own browser PID and observes a replacement ready browser. URI tests use a COM argument double and a harmless recipient double. The outbound encoding test isolates the new trust check with an explicit trusted-source stub; its results are encoding evidence, while native policy and actual navigation checks establish the boundary evidence.

The external-link allowlist was tested without opening external sites. Actual system-browser launching and injected frame-navigation scenarios were not exercised. Unicode URI equivalence is verified natively; a real executable path containing non-ASCII characters was not tested. The local document's content integrity, trusted-page XSS, the remaining window-message protocol, and the integrated privileged host require further review. APP-012 signing/authenticity remains open. These checks do not protect against an attacker who can replace the allowed local file.

## Configuration review

The new actual-storage regression passes exact-capacity output with a sentinel byte, undersized-output rejection, UTF-8 round trip, every shorter length of its valid fixture, modified version/nonce/ciphertext/tag/CRC, appended data, invalid arguments, the 65,536-byte payload boundary, and oversized ciphertext/save rejection. Existing close-failure, concurrent thread/process writers, collision, long-name, and per-thread diagnostic regressions also pass. Files live only in private temporary test directories. The tests do not load application configurations or validate the application's settings schema.

The module/header comments incorrectly claimed ChaCha20-Poly1305, DPAPI, HMAC key derivation, and nonce regeneration on load. Comments now match the actual AES-256-GCM implementation and reconstructible identity-derived key. Configuration implementation bytes outside comments are unchanged. No key, schema, encryption format, or migration behavior changed. APP-011 remains open; a protected-key migration must preserve existing preference recovery. The authentication credential store is separate.

## Build and reproduction

Use the MSVC/SDK environment recorded in 2026-12-07_stage02_followup.md. This PC uses MSVC 14.52.37025 and Windows SDK 10.0.26100.0. The harness script performs rc and cl /W3 /MT /EHsc builds with the bundled WebView2 headers/loader and actual resources. menu_origin.h links the Windows urlmon/shlwapi libraries; external-link routing uses shell32. No dependency was downloaded.

```powershell
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-policy-native" -Mode trust
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-policy-login # %" -Mode login
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-policy-settings" -Settings
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-policy-write-failure" -Mode write-failure
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-policy-text" -Mode text
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-policy-callbacks" -Mode callbacks
py -3 tools/test_config_validation.py
py -3 tools/test_config_close_failure.py
```

Use -HostSourcePath pointing to the saved checkpoint's menu_webview.cpp to reproduce the expected failing native trust test. The same test harness compiles against saved source through an explicit compatibility adapter for the test-only trust state. Adjacent native test commands and per-command exit codes are recorded in native-results.json. Configuration builds use the actual C module, /std:c11, and Windows cryptography. They retain existing warning C4267 at BCryptHashData's identity-length argument. The observed WebView harness builds reported no warnings. No full shipping binary was built, installed, or released.

Source files changed are menu_webview.cpp and the new menu_origin.h, plus comment-only rr_config_crypt.c/.h edits. Test changes are menu_startup_harness.cpp, test_menu_startup.ps1, test_menu_outbound.py, and new test_config_validation.py. MASTER_TASKS.md, BUG_TRACKER.md, FEATURE_MATRIX.md, and PROJECT_STATUS.md record the current scope and remaining work.

## Evidence and rollback

Evidence is in the adjacent 2026-12-07_webview_trust directory. It includes the expanded baseline failure, the intermediate Unicode failure, parser diagnostic, final native/UI results, actual write-failure stage logs, adjacent native regressions, configuration checks, source hashes, and final acceptance exit records. Earlier UI samples are retained separately from final acceptance. No new screenshot or performance improvement is claimed.

Pre-work source, test tools, tracker copies, and HEAD are in C:/Users/hgjk/AppData/Local/Temp/nexus-webview-trust-3e0c32b5673843c681f638bccb509731. Configuration source/header copies were saved before their comment edits. To roll back, compare later changes first, restore the chosen host/test/tracker files together, and remove newly added files only if they remain unmodified. Configuration comment restoration is optional and restores inaccurate descriptions; encryption behavior is identical. Temporary checkpoints do not replace the pending repository-wide backup. Unrelated local edits were preserved; no commit or push was made.

APP-007 is verified for this standalone boundary. APP-011, APP-012, APP-023, later shared-state mutations, broader callback tests, full dependency/DPI/runtime validation, and release gates remain open.

02 | APP-007 boundary and config validation | Host, origin policy, comment corrections, tests and trackers | Harness/config builds exit 0; existing C4267 | Native baseline failure, corrected trust/UI/write-failure tests, corruption and adjacent regressions | Standalone only | VERIFIED for stated checks; stage 02 PARTIAL | Protected-key migration, retained-handle attribution
