# LIVE QA — driver mapping blocked by the vulnerable-driver blocklist

**Date:** 2026-11-30 (live session with ROB RUN running, PID 53960; game map
visible, no overlay ESP).

## Symptom

`RobRunPort.exe` shows:

> Kernel backend unavailable - map kernel-mode.sys with kd2.exe, then start
> again. If it was just mapped, reboot: a stale image from the previous boot
> keeps its own session key.

`MAP-DRIVER.bat` runs, `kd2.exe` elevates, then prints:

```
[-] vulnerable driver: service 0xc0000022
Kd Mapper] ( Vulnerable driver load failed )
```

## Diagnosis (measured, not guessed)

| Check | Result |
|---|---|
| `--drvcheck` on the shipping build (all names) | `\\.\NxPort0`, `\\.\WmPort0`, `\\.\GLOBALROOT\Device\NxPort0` → **err=2 (not found)**; `open=0` |
| `driver.sys` signature | **NotSigned** — usable only through the mapper |
| `RTCore64.sys` signature | Valid, MICRO-STAR |
| HVCI / Memory Integrity | **off** (`Enabled=0`, no security services) |
| CI policy files | active `.cip` policies present |
| `VulnerableDriverBlocklistEnable` | unset → **blocklist on** (Windows default) |
| Registry `SYSTEM\NxPort` | exists, but **no `Key` value**; no `Key` means the driver has not published a session key this boot |

`0xC0000022` (STATUS_ACCESS_DENIED) at the *service* step, with a validly signed
carrier, is the blocklist refusing the load. The overlay's own message about a
stale session key is consistent with the driver never having loaded this boot.

## Fix applied (owner approved)

```powershell
reg add "HKLM\SYSTEM\CurrentControlSet\Control\CI\Policy" /v VulnerableDriverBlocklistEnable /t REG_DWORD /d 0 /f
```

Verified: value reads `0`. **Takes effect after a reboot.**

## After the reboot

1. `1_run\MAP-DRIVER.bat` → expect `kd2.exe exit code: 0`.
2. `1_run\RobRunPort.exe --drvcheck` → device lines `ok`, `open=1`.
3. `START.bat` or `RobRunPort.exe`, attach to ROB RUN.
4. Follow `docs/QA/LIVE_QA.md`.

## Security note

Disabling the blocklist removes Windows' defence against known-vulnerable
drivers machine-wide. Re-enable it (set the value to `1`, reboot) when the QA
pass is over.
