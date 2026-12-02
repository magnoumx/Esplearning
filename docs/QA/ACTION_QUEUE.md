# Container take / buyer sell action queue

Date: 2026-12-02

## Implementation
- `2_src_port/rr_game.c:game_inventory_action_tick` is a serialized queue: one
  action per `action_interval_ms`, only while the game is focused, the menu is
  closed and freecam is off.
- **Container take**: resolves the live `TakeAllInputUpdater` instance the game
  creates while a container dialog is open. Reads `_itemMoveModel` (0x38) and
  `_takeItems` (0x70), validates the class, then invokes
  `ItemMoveModel.TakeItems` (RVA `0xA44710`) through one remote x64 stub with
  the game's own list. The tool does not invent slots or item ids.
- **Buyer sell**: resolves the live `BuyerMessageSenderUpdater` instance and
  invokes its `OnDeal` method (RVA `0xD19DF0`); the game sends the finalize-sell
  message for the deal currently shown in its buyer dialog.
- Both paths allocate a small remote RWX page, pass out-struct buffers for the
  managed return/error values, wait 1.5 s, and free the page only when the
  thread completed.
- UI/config: `auto_container_take`, `auto_buyer_sell`, `action_interval_ms`
  (defaults off; 750 ms).

## Verification
- `build_port.bat` -> `BUILD_OK`, render gate 10/10, goldens 0 mismatches.
- `scene_test --ui-test` -> 193 keys, 0 drift (new controls bound).
- `build_loader.bat` -> `BUILD_OK -> Nexus.exe`.
- Live smoke: loader/overlay start and menu render; the current EAC session
  entered the world, but the new driver read path stopped publishing a world
  snapshot (`No game`), so a container/buyer dialog could not be reached.

## Status
**Implementation built; live action proof BLOCKED by the EAC/world snapshot
failure.** Do not mark container/buyer `LIVE_VALIDATED` until an actual
container list and buyer deal are observed changing in the game.
