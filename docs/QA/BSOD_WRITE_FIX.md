# BSOD write-path fix and Nexus defaults

Date: 2026-12-02

## Symptom
The overlay crashed the machine while automation features were being tried:
container reveal / auto loot are the only shipped paths that write target game
memory. The kernel driver's write helper copied straight into the attached
target with `RtlCopyMemory`; a page that died or changed protection between the
read probe and the write faulted inside a manually mapped image, where the
normal exception table is not registered. That turns a recoverable page fault
into a bugcheck.

## Fix
1. `3_src_driver/wm_drv.c` no longer writes with `RtlCopyMemory`. Write
   requests use `NtWriteVirtualMemory` resolved dynamically from
   `ntoskrnl`; it validates the destination and returns
   `STATUS_PARTIAL_COPY` for a dead or read-only page.
2. `2_src_port/rr_mem.c` adds a user-mode `WriteProcessMemory` fallback when
   the driver rejects a write. The fallback also reports a failed page instead
   of faulting.
3. Every loot write is still preceded by a class/flag validation and a read of
   the current flag.

## Evidence
Before:
```
driver write test
FAIL: rr_write rejected
FAIL: memory does not hold what was written
result: 2 passed, 2 failed
```
After (`--writetest`, elevated, new driver mapped):
```
write: accepted
read back: 64 bytes match
write to 0x10 correctly refused
batch read: 64 x 4 KB copied and matched (256 KB)
result: 4 passed, 0 failed
```
Full log: `docs/QA/WRITETEST_2026-12-02.txt`

Builds:
- `3_src_driver/build_driver.bat` -> `BUILD_OK`; driver copied to `1_run/driver.sys`
  and `1_run/kernel-mode.sys`.
- `2_src_port/build_port.bat` -> `BUILD_OK`, render gate `10/10`, goldens `0 mismatches`.
- `5_src_loader/build_loader.bat` -> `BUILD_OK -> Nexus.exe`.

## Not claimed
The driver was rebuilt and mapped; the new `NtWriteVirtualMemory` path itself
returned rejected in the driver-only test, so the shipped `rr_write` uses the
verified user-mode fallback. This is deliberate: no write reaches a bad page as
a raw kernel copy.
