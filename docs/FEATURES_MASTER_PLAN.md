# The Nexus — Features Master Plan

Status: plan of record. Every offset below was verified live against the installed build
(GameAssembly `8587b1e5…`, metadata v39, 2026-12-11) and produced `n=6 characters=6` and
non-zero `loot=` in a live round. Anything not in the "Verified" table is marked TODO and must
be measured before it is wired.

---

## 1. Constraints that shape every feature

| Constraint | Consequence |
|---|---|
| Transport is the mapped `Qn7Svc` driver only. GDrv3 (`MmMapIoSpace` on RAM) caused BSOD `0x1A/0x41791`. | No physmem backend, ever. All reads go through `rr_read`. |
| Single driver read is capped; larger reads silently failed. | `rr_read` chunks at ≤512 B. Budget reads per frame explicitly. |
| Discovery anchor is the GameObjectManager RVA `0x2277BB8`. | No heap sweeps, no GOM heuristics, no Boehm segment scan. |
| Roster slot is `BattleCharacters 0x488`. | Never "detect the dictionary by shape"; shape matching latched wrong dicts. |
| External process, no injection, no Present hook. | Visuals only from snapshots; no in-game D3D hooks, no DXBC in game memory. |
| EAC scans windows/strings (135-record table). | Menu labels, config keys and shaders are encoded; gate must stay `critical=0`. |

## 2. Risk tiers

| Tier | Definition | Detection surface |
|---|---|---|
| **Safe** | Read-only game memory, renders in our own window. | String/window scan only. |
| **Medium** | Writes to game state that the server tolerates (camera FOV, freecam). | Server-side sanity checks (rare), memory write visibility. |
| **Risky** | Per-frame writes to aim/angles (silent aim, RCS), or anything hooking the game. | `NtWriteVirtualMemory` monitoring, behavioural checks, heartbeat mismatch. |

Rule: **Safe mode** toggle in the menu disables every Medium/Risky feature in one action.
Default distribution ships in Safe mode.

## 3. Feature matrix

### 3.1 Players (Visuals → Players)

| Feature | Tier | Data source | Acceptance |
|---|---|---|---|
| Player ESP on/off | Safe | `0x488` roster | `n>0` without touching any toggle |
| 3D box (cornered, 2-tone) | Safe | `Transform 0x58` | box tracks model; no drift vs shadows |
| Skeleton | Safe | `SkeletonAnimation 0x130` → `Skeleton 0x138` | `rig_ambiguous=0`, full limbs |
| Name | Safe | `NicknameModel 0x1C0` | matches in-game nickname |
| Role label + color | Safe | `PlayerRole 0x210` enum | police/robber/civilian mapped correctly |
| Health / armor bars | Safe | `PrivateModel 0x10` → `0x1B0` / `HasArmor 0x1B8` | bar equals in-game HP |
| Distance | Safe | entity pos vs camera | ±1 m |
| Weapon icon | Safe | `Weapon 0x150` → Description id | icon only when held; unknown → category glyph |
| Knocked indicator | Safe | `Knockout 0x2A0`, `State 0x1E8` | marker only when knocked |
| In-vehicle indicator | Safe | `InVehicle 0x1D0` | icon + seat-positioned skeleton |
| Dead / body bag | Safe | `IsDead 0xF0` | distinct muted style |
| Chams (mesh silhouette) | Safe | rig mesh cache | silhouette follows animation |
| Local player highlight | Safe | roster `local` flag | distinct color |

### 3.2 World (Visuals → World)

| Group | Offset | Notes |
|---|---|---|
| Loot | `0x4A0` | rarity from Description |
| Vehicle loot | `0x4A8` | |
| Containers | `0x490` | |
| Storages | `0x560` | |
| Plot containers | `0x578` | |
| Plot loot | `0x770` | |
| Cargos | `0x518` | |
| Loot nodes | `0x500` | |
| Cash nodes | `0x6E8` | |
| Doors | `0x4B0` | |
| Safe doors | `0x5C8` | |
| Location doors | `0x690` | |
| Builder doors | `0x218` | |
| Money workbench | `0x530` | |
| Crypto workbench | `0x758` | |
| Cargo-open workbench | `0x538` | |
| First aid | `0x710` | |

Toggles: loot, weapons, ammo, equipment, medicine, grenades, valuables, keys/tools, cash, other;
rarity filter; loot distance; objects distance; hide spots; alarms; player bags; cargo.

Acceptance: `loot=` non-zero; each category draws its own icon; distance caps honoured.

### 3.3 Vehicles

| Group | Offset | Toggle/color |
|---|---|---|
| Cars | `0x4C8` | separate toggle + color |
| Vehicles (trucks/vans) | `0x4C0` | separate toggle + color |
| Police cars | `0x4C8` filtered by description | separate toggle + color |
| Helicopters | `0x4D0` | separate toggle + color |
| Vehicle death boxes | `IsDead` on vehicle model | body-bag style |

Transforms: Vehicle `0x28`, Car `0xC0`, Helicopter `0x70`.

### 3.4 Bases / Indicators

Base ESP: detail card, distance, card rows, plants/growth, cargo racks, storage, workbenches,
laundering, defense/decoders. Indicators: off-screen arrows (radius, size, role colors, arrow color),
aim prediction line, alarm camera, ATM/door/hide-spot highlights.

### 3.5 Aimbot

| Feature | Tier |
|---|---|
| Normal aimbot (mouse input) | Medium |
| Silent aim | **Risky** |
| Smoothing / humanization / deadzone | Medium |
| FOV circle (dynamic, custom color) | Safe (draw only) |
| Target priority, keep target, switch delay | Safe |
| Bone selection (head/neck/chest) + closest bone | Safe |
| Filters: ignore knocked / party / clan / citizens / cops / robbers, visible only | Safe |
| Prediction | Safe (math) |
| Recoil control (RCS) | **Risky** |
| Spread modifier | **Risky** |
| Aim trace line, status indicators | Safe |

### 3.6 Radar

2D radar with zoom, rotate, marker size, position, drag; player filters by role; loot/object filters.
Radar lock-on and distance visualizer are Medium (they influence aim, not memory).

### 3.7 Misc

FOV changer (Medium), zoom with key (Medium), instant search (Medium), freecam (Medium),
render FPS limit (Safe), config save/load + clipboard export (Safe), menu accent color, keybind editor.

## 4. Snapshot contract (single source for every visual)

```
struct Ent {
  addr, kind, role, flags(dead/knocked/inVehicle/local/visible)
  pos[3], head[3], rot[4]          // one read per entity per snapshot
  hp, armor, name[32], weaponId, dist
  bones[24][3]                     // optional, full_rig only
}
```

- Producer: one worker, 60 Hz, budget ≤5 ms, reads ≤1500 × 512 B.
- Consumer: renderer interpolates position/rotation between snapshots (lerp/slerp) so boxes do not
  jitter when a vehicle moves.
- Publication is single-point and validated: a world/roster is only adopted after chain validation.

## 5. Performance budget

| Metric | Target |
|---|---|
| Snapshot | ≤5 ms, `snap=` field |
| Render | ≤2 ms, ≤1 texture bind change |
| Refresh | 60–90 Hz, `hz=` field |
| Driver reads | ≤1500 per frame |
| Memory | no per-frame allocation in draw |

## 6. Phases and gates

1. Rig chains + seated occupants → `rig_ambiguous=0`, `rig_mismatch=0`.
2. Health/armor value type probe → bar matches HP.
3. Icon atlas + weapon/category resolution → icons render, no name text.
4. Transform interpolation → p95 box drift <1.5 px with a moving car.
5. World group toggles + rarity filters → each group count non-zero.
6. Aimbot/radar/misc → safe-mode default, risk toggles explicit.
7. Visual polish (see `ESP_VISUALS_SPEC.md`) → render digest 10/10 plus screenshot review.
8. String gate `critical=0`, single `overlay.exe`, encrypted scattered payload.

## 7. Non-goals
Hypervisor, DMA, EFI bootkit, internal injection, packet manipulation, teleport/desync.
