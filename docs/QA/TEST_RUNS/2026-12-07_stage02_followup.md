# Stage 02 dispatch, outbound text, and callback ownership

This is a completed standalone repair unit within an incomplete stage 02. It changes generic WebView message delivery and COM ownership. External authentication, application persistence, game data, and cleaner operations remain test doubles in the UI harness. No driver, mapper, injection, anti-cheat, aiming, or live-game functionality was exercised or improved in this unit.

## Implementation and baseline evidence

The public br_menu_post entry point previously called WebView directly on its caller's thread. The isolated native test recorded 1,024 wrong-thread calls from eight producers. The host now copies messages into a locked queue and drains it on the menu thread. Teardown closes the queue before releasing WebView. Preference-save notifications use the same path. The corrected test records zero wrong-thread calls, preserves caller-buffer contents and per-producer order, and passes close/reopen isolation and ten producer/shutdown races. The fake sink verifies ownership and dispatch; it does not establish a browser crash from the original code.

APP-020 previously widened UTF-8 bytes as individual code units. Native baseline tests failed signed and unsigned Unicode, malformed-input rejection, and script-fallback control escaping. The sender now strictly converts UTF-8 and uses the existing JSON string escaping for the fallback. It copies the reusable signer envelope before entering COM. A test overwrites the real signer's buffer during a rejected mock COM send and verifies that the fallback retains the original payload. This models reentrancy and does not claim an observed real-browser reentrancy event. All six corrected transport cases pass.

The actual login DOM also contains the test-double authentication message with Arabic text and a supplementary-plane emoji in both reopen cycles. ExecuteScript reads document.body.textContent to confirm arrival. This is browser delivery evidence for APP-020. Message authenticity is a separate open issue under APP-012, including the existing unsigned fallback.

APP-021 covers the four callback adapters' non-atomic reference counts and invalid QueryInterface output handling. The saved baseline fails the null-output check and concurrent counting. The current adapters share WRL RuntimeClass ownership with an explicit E_POINTER guard. The test invokes each interface, acquires 80,000 references on eight threads, releases them on eight threads while retaining owner references, and verifies final destruction through a weak pointer to a captured object. All four adapters pass. This is an isolated native concurrency and ABI check, not proof that a previously reported application crash had this cause.

The unused generic wv2_cb.h header and its host include were removed after searches of active source and build consumers. Four typed adapters remain in wv2_cb_impl.h. RuntimeClass allocation uses WRL::Make, retaining the previous allocation-failure exception behavior. The baseline header copies are preserved outside the checkout.

## Actual browser regressions

APP-022 was reproduced separately using a compile-time delayed environment factory in the standalone harness. No real browser is created in callbacks mode. Recovery superseded the first pending request, but delivering that request's failure started a third initialization in the baseline. The test exited 1. Each request now captures a generation and owner window. Recovery and teardown invalidate the old generation before closing the controller. Stale environment responses are ignored; a stale controller is closed. Page-message and process-failure handlers also require the current generation and sender.

The corrected callbacks mode passes ten checks, including ignoring old failures after recovery and reopening, preserving the current request's one fallback attempt, and reporting the final failure. This reproduces environment failure handling under controlled scheduling. Successful delayed-controller delivery is guarded in source but has no separate injected-completion test. Browser modes below exercise ordinary successful creation and real crash recovery.

Both modes compile and link the production host, callback header, embedded pages, configuration table, and message signer. They run as the current Windows user. The tests use private profile directories and terminate only the test's own browser PID for recovery checks.

| Check | Login | Settings |
|---|---|---|
| Start and reopen, two cycles | PASS | PASS |
| Arabic and emoji in rendered-page DOM | PASS, both cycles | Not asserted |
| Window resize and simulated DPI bounds | PASS | PASS |
| Hide and show | Not asserted | PASS |
| NavigationId-tracked page reload | PASS | PASS |
| Late readiness after injected native timeout | PASS | PASS |
| Fresh recovery deadline after 16 seconds | PASS | PASS |
| Environment/controller recovery | PASS | PASS |
| Confirmed browser exit and replacement PID | PASS | PASS |
| F5 after injected native error | PASS | PASS |
| Shutdown | PASS | PASS |

After the APP-022 edit, final login startup samples were 6,844 ms with a new private profile and 1,437 ms on reopen. Shutdown samples were 31 and 15 ms. Settings samples were 4,313 and 2,125 ms, with shutdown at 31 and 47 ms. Each mode ended with RESULT failures=0 and process exit 0. Text-only mode passed all three inbound encoding checks with exit 0. These are individual samples, not a performance distribution or an optimization comparison. Browser modes and text-mode compilation overlapped, so these runs are unsuitable for a controlled performance comparison.

Evidence in the adjacent 2026-12-07_stage02 directory includes dispatch/outbound/callback baseline and corrected logs, JSON exit-code records, login/settings final result and stage logs, and the final initialization/clock/lifecycle/storage/security regressions. No new screenshot or long-running soak result is claimed.

## Reproducible build and supported test commands

These are standalone harness commands, not a production release build. On this PC the compiler is MSVC 14.52.37025 and the Windows SDK is 10.0.26100.0. The WebView2 loader file reports 1.0.2792.45; this is its file version, not a verified SDK package or installed browser-runtime version.

Prepare this PowerShell environment from the repository root.

```powershell
$toolset = 'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025'
$sdk = 'C:\Program Files (x86)\Windows Kits\10'
$env:PATH = "$toolset\bin\Hostx64\x64;$sdk\bin\10.0.26100.0\x64;" + $env:PATH
$env:INCLUDE = "$toolset\include;$sdk\Include\10.0.26100.0\ucrt;$sdk\Include\10.0.26100.0\shared;$sdk\Include\10.0.26100.0\um;$sdk\Include\10.0.26100.0\winrt"
$env:LIB = "$toolset\lib\x64;$sdk\Lib\10.0.26100.0\ucrt\x64;$sdk\Lib\10.0.26100.0\um\x64"
py -3 tools/test_menu_dispatch.py
py -3 tools/test_menu_outbound.py
py -3 tools/test_webview_callbacks.py
py -3 tools/test_bridge_init.py
py -3 tools/test_menu_startup_clock.py
py -3 tools/test_menu_thread_lifecycle.py
py -3 tools/test_config_close_failure.py
node tools/test_security_denials.mjs
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-stage02-login-check" -Mode login
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-stage02-settings-check" -Settings
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-stage02-text-check" -Mode text
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-stage02-callback-check" -Mode callbacks
```

The Python tests invoke cl on extracted production blocks or included source with test boundaries. The outbound test links the real menu_message_signing.c. The callback test includes the real SDK interfaces and callback header. The UI script runs rc, compiles config_table.c and menu_message_signing.c, then compiles/links the host harness with /W3 /MT /EHsc. Compiler and link commands are visible in tools/test_menu_startup.ps1 and the Python tools. Final native/UI builds exit 0. The storage build retains the existing C4267 warning in rr_config_crypt.c at BCryptHashData. Full shipping binaries were not rebuilt, installed, or replaced.

To test saved baselines, pass the checkpoint's menu_webview.cpp as the first argument to the dispatch/outbound tools and its directory as the first argument to the callback tool. Baseline exit 1 is expected; corrected source must exit 0. Exit codes are recorded per invocation so a later successful command cannot hide an earlier failure.

For APP-022, use tools/test_menu_startup.ps1 -Mode callbacks with -HostSourcePath pointing to generation-before/menu_webview.cpp in the checkpoint. The baseline fails superseded_failure_ignored. Without -HostSourcePath the current host passes ten cases. Never use callbacks-mode executables for actual browser acceptance; that mode replaces the environment factory deliberately.

Implementation files changed in this unit are 2_src_port/menu_webview.cpp and 2_src_port/wv2_cb_impl.h, with the obsolete 2_src_port/wv2_cb.h removed. Regression changes are tools/test_menu_dispatch.py, tools/test_menu_outbound.py, tools/test_webview_callbacks.py, tools/menu_startup_harness.cpp, and tools/test_menu_startup.ps1. Tracking changes are MASTER_TASKS.md, BUG_TRACKER.md, FEATURE_MATRIX.md, PROJECT_STATUS.md, this report, and evidence files. Earlier configuration/security source changes remain separately recorded in the preceding reports.

## Resource and dependency review limits

All three HTML pages have active consumers. app.rc embeds login.html as IDR_LOGIN_HTML, menu_v2.html as IDR_MENU_V2, and menu.html as IDR_MENU_HTML. navigate_menu selects login mode or the configured ui/menu_v2 preference. They were retained. Similar menu filenames are not sufficient evidence of dead code.

The reviewed callback implementation uses the already installed Windows SDK and adds no downloaded dependency. Bundled WebView2 headers and loader are present, but a package manifest establishing the SDK's exact provenance was not found in the inspected SDK folder. Compatibility of the APIs used here is demonstrated only by the successful local build and browser runs. Wider dependency inventory, license/provenance verification, and clean-checkout packaging remain pending.

The mailbox accepts trusted internal messages and has no hard size cap. Tests establish correctness for the stated load, not bounded memory under an unlimited producer. Allocation failures emit a diagnostic. Closed-queue posts are ignored. No whole-process leak or extended stability claim is supported by this work unit.

APP-022 adds request-generation discrimination with the delayed-environment evidence above. Broader injected successful-controller scenarios and later shared BR_Config mutations remain open. Cleaner worker messages were not modified or exercised. I-050 remains PARTIAL.

## Rollback and release status

The pre-unit checkpoint is C:/Users/hgjk/AppData/Local/Temp/nexus-stage02-finish-20fb6b202b6c410798f8e6209d876653. It contains menu_webview.cpp, both original callback headers, MASTER_TASKS.md, BUG_TRACKER.md, and FEATURE_MATRIX.md. PROJECT_STATUS.md is preserved there from HEAD; its worktree diff before this note consisted only of the four inserted standalone-status lines. Its generation-before subdirectory preserves the host and callback header immediately before APP-022. Test build directories are beneath it. The checkpoint is temporary storage and does not replace a repository-wide backup.

After the final functional edit, all six post-generation native source regressions exited 0, as did login, settings, text, and delayed-environment harness modes. Seven whitespace-only lines in the host were then cleaned; an explicit byte comparison confirmed unchanged non-whitespace content. The scoped tracked-file whitespace check exited 0. This does not certify the unrelated worktree changes. Source hashes in the adjacent evidence directory identify the final files.

For rollback, first compare current files with these saved copies to preserve any later edits. Restore the selected host, both callback headers, and tracking copies together. Restore wv2_cb.h because the saved host includes it. New regression tools and evidence can remain as historical records. No Git reset or cleanup is required. The repository's extensive unrelated local changes were preserved. No commit, push, installation, or release candidate was created.

Stage 02 is PARTIAL. Completed checks cover the public dispatch path, outbound encoding, callback ownership, superseded environment failures, standalone browser regressions, and the earlier initialization/storage repairs. Remaining shared-state and broader request-lifetime verification, resource measurements, authentic service integration, clean builds, physical DPI checks, and release gates retain their open status.

02 | UI dispatch, APP-020/021/022 | Host, callback adapters, standalone tests and trackers | Native and UI builds exit 0; existing storage warning | Baseline failures, corrected native regressions, delayed environments, real browser modes, Unicode DOM evidence | Standalone only; external services offline | VERIFIED for stated checks, stage 02 PARTIAL | Shared configuration mutations, resource measurements
