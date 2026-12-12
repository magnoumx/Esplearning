# Spoof Procedure — Step by Step

Updated 2026-12-11. Follow this EXACT order for best results.

---

## Before You Start

- **Fresh Windows account** — don't reuse an account that was banned
- **Close all games** — no Fortnite, ROB RUN, or any EAC game running
- **Close Epic Games Launcher** — it can start EAC in the background
- **Close Steam** if testing a Steam EAC game
- **Run as Administrator** — right-click → Run as administrator

---

## Procedure

### Step 1: Reboot Clean (REQUIRED first time or after a ban)

If this is your first spoof or you were previously banned:

```
1. Reboot the PC
2. Do NOT launch any game after reboot
3. Go straight to Step 2
```

A fresh reboot ensures:
- SMBIOS WMI cache is rebuilt from firmware (not stale spoofed values)
- No leftover EAC kernel driver in memory
- Clean Amcache/BAM/Prefetch state

**If you already spoofed this boot and just want to re-spoof**: skip reboot,
go to Step 2.

### Step 2: Run the Spoofer

```
1. Right-click NexusLoader.exe → Run as administrator
2. Sign in with your license key
3. Select the anti-cheat product (Easy Anti-Cheat for Fortnite/ROB RUN)
4. Click SPOOF
5. Wait for "Spoofed successfully"
```

What happens under the hood:
- New hardware identity generated (manufacturer, serials, UUID, MAC)
- SMBIOS physical firmware table rewritten in RAM
- NDIS miniport MAC addresses patched in kernel
- Disk cached descriptors patched
- Registry identifiers rotated (MachineGuid, ProductId, etc.)
- GPU/EDID/Volume serials spoofed
- EAC TPM quote key evicted

### Step 3: Click CLEAN TRACES

```
1. Click "Clean Traces" button
2. Wait for "Deep clean complete"
```

This removes all evidence of the spoof:
- System/Application/Setup event logs cleared
- ShimCache, Amcache, BAM, MUICache, Prefetch wiped
- ETW kernel sessions flushed
- Steam auth/ssfn cleaned
- EAC/Sentry/EOS trace files cleaned
- DNS/ARP cache flushed

### Step 4: Close the Spoofer

```
1. Close NexusLoader (click X)
2. The exe schedules itself for deletion — it will be gone after next reboot
```

### Step 5: Launch the Game

```
1. Open Epic Games Launcher (or Steam)
2. Launch the game normally
3. EAC starts and reads the spoofed hardware values
```

**Do NOT restart between Step 4 and Step 5.** The kernel memory patches
(SMBIOS physical table, NDIS MAC, disk descriptors) are in-memory and
survive until reboot. Rebooting erases them.

### Step 6: After Playing

When done playing:
- Close the game normally
- The spoofed values persist until reboot
- Next time you want to play: run the spoofer again (Step 2)

---

## When to Reboot

| Situation | Reboot? |
|---|---|
| First spoof ever | ✅ Reboot BEFORE spoofing (clean state) |
| Re-spoofing same session | ❌ No reboot needed |
| After getting kicked/banned | ✅ Reboot, then re-spoof with Re-seed |
| Want to restore original HWIDs | ✅ Click Revert → auto-reboots |
| Between spoof and game launch | ❌ **NEVER** — erases kernel patches |

---

## If You Get Kicked

```
1. Close the game
2. Reboot the PC
3. Run NexusLoader
4. Click RE-SEED (generates completely new identity)
5. Click SPOOF
6. Click CLEAN TRACES
7. Close NexusLoader
8. Launch game on a NEW ACCOUNT
```

Re-seeding generates a new identity set. The old spoofed values may be
flagged server-side, so a fresh seed + fresh account gives the best chance.

---

## Troubleshooting

| Problem | Solution |
|---|---|
| "Spoof incomplete" | Check which vectors failed. Disk serial 0000 is normal for some NVMe drives. |
| BSOD during spoof | Should not happen with current build. If it does, save the minidump. |
| Partial (4/7 spoofed) | SMBIOS shows in Serials tab only after the FIRST reboot post-spoof. Normal. |
| Game won't start after spoof | Check if EAC service is running: `sc query EasyAntiCheat_EOS` |
| E-0503 SecurityViolation | Tool detection. Re-seed + new account. Check docs/EAC_ROBRUN_ANALYSIS.md |
