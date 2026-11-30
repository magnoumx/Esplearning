# FIRST-RUN BOOTSTRAP — fresh PC, no manual Windows edits

**Problem on a clean Windows 11 machine:** the mapper's signed carrier
(`RTCore64.sys`) is on Microsoft's vulnerable-driver blocklist, and HVCI (Memory
Integrity) refuses mapped images. Both give `0xC0000022` and the transport never
loads. Confirmed on the QA machine 2026-11-30 (`LIVE_QA_BLOCKLIST.md`).

**Fix, implemented in `Nexus.exe` (loader):** the launcher detects the state and
does the whole sequence itself. The user runs Nexus once and follows one reboot
dialog; nothing is edited by hand.

## Sequence

| Step | Condition | Action |
|---|---|---|
| 1 | driver device absent **and** blocklist enabled or HVCI on | disable `VulnerableDriverBlocklistEnable`, disable HVCI `Enabled`, write a `RunOnce` entry, show a "Reboot now?" dialog, reboot |
| 2 | after reboot, device absent, blocklist off | map the embedded driver through the embedded mapper, verify the device, start the overlay |
| 3 | device present | map skipped, overlay starts |

`RunOnce` (`HKCU\...\RunOnce\NexusResume`) relaunches the same executable after
the reboot, so stage 2 happens on its own.

## Why a reboot is unavoidable

Both settings are read by the kernel at boot. Even a successful registry write
does not affect the running session; `kd2` will keep failing until the next boot.
This is why the overlay's original message said "reboot if it was just mapped".

## What the user sees

```
[1/5] checking the kernel transport
[2/5] preparing the kernel transport (first run)
      vulnerable-driver blocklist disabled
      Memory Integrity (HVCI) disabled      (only when it was on)
      reboot now?  [OK / Cancel]
```

After the reboot the console continues by itself:

```
[2/5] mapping the transport
      transport loaded
[5/5] overlay started
```

Cancel keeps the machine running and prints "reboot, then run Nexus again".

## Requirements

- Nexus must run elevated (its manifest already does); the registry writes are
  under `HKLM`.
- Secure Boot + HVCI off is what the mapper needs; HVCI is handled above, Secure
  Boot does not block kdmapper.

## Security note

Both settings are machine-wide security features. On a dedicated QA/gaming
machine that is the intended state; on a shared machine they should be restored
(value `1`, reboot) after testing.
