RR Studio INTERNAL - selected feature source files

Silent Aim:
  internal/rr_enhancements.cpp  - silent path/worker and writes
  internal/rr_int_main.cpp      - target publication and integration
  features/aim/rr_aim.c/.h      - shared target selection
  game/rr_enhancements.h       - public integration declarations

No Spread and No Recoil:
  internal/rr_enhancements.cpp  - model lookup and field work
  game/rr_weapon_patch.h       - save/zero/restore helpers

Menu settings:
  ui/menu_bridge.h
  ui/amphetaminehaxx/src/ui/tab/draw-aim/draw-aim.cpp
  ui/amphetaminehaxx/src/ui/tab/draw-misc/draw-misc.cpp

No Sway: NOT implemented. The legacy
ui/amphetaminehaxx/src/menu/settings/misc/misc.cpp/.hpp files contain only
an unused no_sway boolean. They are included here to document that fact,
not as a working feature.

This is a feature-reference selection, not a standalone build. Use
RR-Studio-Internal-SOURCE-2026-11-25.zip for all build dependencies.
Internal compatibility with the installed game has not been verified;
No Spread, No Recoil and Silent Aim effects are not guaranteed.
