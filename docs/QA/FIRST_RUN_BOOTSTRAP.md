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

## Fresh-VM evidence (2026-12-01)

Windows 11 Enterprise Evaluation 26100, 2 GB / 2 vCPU, Secure Boot off, no
`testsigning`, no `nointegritychecks`, Defender untouched. `CI\Config` present
with `VulnerableDriverBlocklistEnable=1` (Windows default).

| Step | Observation |
|---|---|
| before | `kd2.exe kernel-mode.sys` → `vulnerable driver: service 0xc0000603`, exit 1 (`STATUS_INVALID_IMAGE_HASH`) |
| loader (fixed) | wrote `HKLM\SYSTEM\CurrentControlSet\Control\CI\Config\VulnerableDriverBlocklistEnable=0`, `RunOnce\NexusResume=C:\Nexus\Nexus.exe`, rebooted itself |
| after reboot | `kd2.exe kernel-mode.sys` → `exit=0`, `DriverEntry status=0x0` |
| after reboot | `RobRunPort.exe --drvcheck` → `\\.\NxPort ok err=0`, `derived_key=9BE5C4F6 registry_key=9BE5C4F6 present=1`, `open=1` |

**Defect found and fixed:** the loader wrote `CI\Policy`, but Windows 26100
enforces the value from `CI\Config`. `CI\Policy=0` alone still returned
`0xC0000603`. Both the reader and writer now use `CI\Config`.

**Resume needs one UAC click.** `RunOnce` starts `Nexus.exe`, whose manifest
requests administrator, so Windows shows the consent prompt at logon before the
resumed run maps the driver. The console then continues without further input.

## Full end-to-end run through Nexus.exe (VM, 2026-12-02)

Clean boot with the driver absent (`--drvcheck open=0`), blocklist value already
`CI\Config=0`, `NXR-JHDEPW-EBPD8A` in `Nexus.ini`:

```
14:08:43 [ .. ]  checking the kernel transport
14:08:43 [ .. ]  mapping the transport
14:09:13 [ OK ]  transport loaded
14:09:14 [ OK ]  key accepted
14:09:14 [ .. ]  waiting for ROB RUN - launch the game now
```

With a window of class `UnityWndClass` present (test stub, not the game) the
loader continued, started the bundled overlay, and the overlay attached:

- `\\.\NxPort ok err=0`, `derived_key == registry_key`, `open=1`
- `C:\Nexus\logs\status.log` lines for the stub pid with `hz≈78`
- `C:\Nexus\logs\wv2_error.log`: `Port menu: embedded menu ready`

The key became `ACTIVE • WINDEV2407EVAL` with the key-derived HWID in the
dashboard, confirming sign-in reached the cloud.

**Second defect found in this run (fixed):** kd2 ignores its argument and maps
`kernel-mode.sys` from its own directory. The loader staged the blob as a
random `dXXXXXX.sys`, so every fresh-boot mapping died with
`kernel-mode.sys is missing` and consumed a repair reboot. The staging name is
now fixed; the run above is with that fix.

**Open:** `NXR-TESTK-000010` shows `READY (UNUSED)` in the dashboard but
`client-verify` still refuses it with `hwid_mismatch` (see I-016).
