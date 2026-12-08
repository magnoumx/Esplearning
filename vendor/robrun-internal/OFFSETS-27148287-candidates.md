# ROB RUN build 27148287 — candidate SDK analysis

Do not inject the build-27093471 DLL into this build. The installed Steam
manifest reports `27148287`; installed input fingerprints on 2026-12-05:

| Input | SHA-256 |
|---|---|
| `GameAssembly.dll` | `31b8ae3934afb20fdc4d384633b746a7b7661c3c95eb72eb41b69321128ffcac` |
| `global-metadata.dat` | `f71de97622ffa5d2d6a1b40eedcc58516ea52e45d8e76495968e77a3b666757b7` |
| `UnityPlayer.dll` | `410852b9efc50a720bba9b110930e7d1ab9dbb00f35499b4f84e3d1172f093f1` |

The supplied archive `robrunsdk_[unknowncheats.me]_.zip` has SHA-256
`d9e6a2ab3743d027a3356d1b6ab849a7eaa586644e295118576239a42c62b912`
and contains one `dump.cs` (SHA-256
`565ffccea44603b5a68361c12a76b3b09fce7baa0a66d4cde9c2983612e5c121`).
The ZIP does not contain source binary hashes; the SDK's
provenance cannot be proven solely from the archive.

## Comparisons

- The supplied dump has 37,610 parsed types versus 37,592 in the prior dump.
  Example TypeDefIndex changes: `WorldEntitiesModel` 3345 -> 3346,
  `UnityEntry` 29368 -> 29385, `BattleCharacterEntityView` 9081 -> 9083.
- A read-only comparison of the project's 176 managed field macros against
  the supplied `dump.cs` found 174 unchanged. Two did not resolve:
  `RR_OFF_VOICE_HIDE_ID` (`VoiceChatBattleParticipantModel.HideObjectEntityId`)
  and the already-disabled `RR_OFF_SLOT_NICKNAME`
  (`BattleCharacterSlotData.Nickname`). No fields were applied.
- In the supplied SDK, `CursorLockModel.Add` is RVA `0xF20D70` and `Remove`
  is RVA `0xF20DE0`. The previous build's `Add` RVA `0xF211A0` is **not a
  function entry** in the currently installed `GameAssembly.dll`: its file
  bytes begin `0D 53 CE 30 07 41 0F B7`. The proposed new RVA begins
  `48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20`.
  These are file-backed `GameAssembly.dll` RVAs, not runtime addresses.
- `BattleEntitiesUpdater.CreateBattleCharacter` is RVA `0x9360B0` in the SDK;
  its installed bytes start `48 89 54 24 10 48 89 4C 24 08`. The older RVA
  `0x9362A0` is now mid-function.
- User-supplied TypeInfo candidate changes (not installed or runtime-verified):
  `Game` `0x81D45F8 -> 0x81D4608`, `BattleModel`
  `0x82655F8 -> 0x8265610`, `BattleUpdater`
  `0x8261D18 -> 0x8261D30`, `CinemachineCore`
  `0x81F00B8 -> 0x81F00C8`. All eight slots fall in the installed
  `GameAssembly.dll` `.data` section. That only establishes file location,
  not live `Il2CppClass*` identity.
- The separately pasted 330-entry header is dated 2026-12-02 and its
  `cham_[removed]_ti` identifier is invalid C++. Its `cham_upd=0x936710`
  disagrees with the supplied SDK's
  `BattleEntitiesUpdater.CreateBattleCharacter=0x9360B0`; it must not be
  merged as-is.

The older DLL's crash was observed at `GameAssembly.dll+0x6DDD34` after 576
Present frames (`0xC0000005`, null read). A stack scan is not a symbolic
call stack, so it cannot establish which feature caused the fault.

**Status:** candidate offline evidence only. Managed removal handling, all
called GameAssembly method RVAs, TypeInfo identities, and live Unity/native
layouts must be revalidated before enabling injection for build `27148287`.
The guarded old-build injector intentionally refuses this build.
