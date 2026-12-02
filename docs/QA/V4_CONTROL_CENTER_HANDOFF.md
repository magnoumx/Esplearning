# Nexus Control Center V4 — implementation handoff

Base: qa/phase00-baseline @ 6d6ec605
This is a new, standalone source implementation of the control center, not a
screenshot and not a CSS patch on V3. It is not yet integrated into WebView2.

## Implemented

- Six real pages: Overview, Appearance, Profiles, Application, Diagnostics,
  Account.
- 66px icon rail, expanded labels on demand, collapse after selecting a page,
  optional top navigation, accessible names and active-page state.
- Ctrl+K page search, theme accent choices, UI scale, density, reduced motion,
  help text controls, local persistence.
- Named local appearance profiles, apply/delete, versioned NX4 export/import,
  explicit preview and apply, one-step undo. No header Save/Load.
- Bounded local console with actual interface events, copy and clear.
- Explicit disconnected host and unverified account status.

## Open and test

Open ui/control-center-v4/index.html in a Chromium browser with
profile-codec.js beside it. Do not launch a game, driver or mapper to test UI.
The page uses no CDN, external font or server calls.

## Profile contract

NX4. followed by URI-encoded JSON, version 1. Allowlisted appearance values
only. No game settings, executable commands, credentials, licence keys,
tokens, personal identifiers, or arbitrary object keys. The code is not
encryption or authentication; it is a portable preference format.

The codec was exercised during creation: one round-trip and five invalid
inputs rejected. Browser, Windows, native host and clipboard integration
have not been executed. Test persistence explicitly: file-origin localStorage
and clipboard access may depend on browser or WebView2 policies.

## Next local agent: V4-01

1. Preserve the working tree and fetch this branch into an isolated worktree.
   Review index.html and profile-codec.js, along with the existing QA reports.
2. Open the actual page in Chromium, capture 630x840, 980x800 and 1440x900
   screenshots. Test both navigation modes, expanded rail auto-collapse,
   keyboard and Ctrl+K, all appearance fields, contrast and forced-colours.
3. Verify named profiles, import/export round-trip, rejection of oversized,
   malformed, unsupported-version, unexpected-key and invalid-value codes,
   diff preview, undo, duplicate names, storage failure and reload.
4. Fix reproduced interface defects and add automated browser tests. Keep
   the profile allowlist strict; never export auth or game configuration.
5. Compare typography and density to the design references. Validate the
   compact layout rather than widening the window to hide overflow.
6. For an ordinary authorized user-mode application, prepare a narrow host
   adapter for appearance preferences, redacted diagnostics and read-only
   session status. Test it inside the actual WebView2 host, with explicit
   connection state and rollback; don't wire game control or privileged loader
   actions. No production menu replacement or merge without review.
7. Record actual evidence in docs/QA/V4_CONTROL_CENTER_QA.md.

Future phase V4-02: reviewed native preference integration and defensive
account/session UX for authorized software. Auth enforcement remains server
authoritative; never invent live session states or signing material.

## Stop / report

PHASE | TASK | FILES | BUILD | TESTS+EVIDENCE | LIVE STATUS | VERIFIED/BLOCKED | NEXT <=2

State SHA before/after, executed commands, screenshots, known failures and
exact next task. The goal is verified real behavior, not a success claim
based on code inspection.
