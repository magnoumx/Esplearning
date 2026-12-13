/* loader_anti_hooks.h - Runtime hook detection
 *
 * Detects common inline hooks and function pointer tampering at runtime.
 * Used during payload initialization to abort if environment is compromised.
 *
 * Checks:
 * - Stack frame tampering (SetJmp/return address validation)
 * - IAT/import table substitution (CRC of IAT entries)
 * - Function prologue patterns (JMP to trampoline = hook)
 * - Memory guards (guarded allocations in debuggers like WinDbg)
 */

#ifndef LOADER_ANTI_HOOKS_H
#define LOADER_ANTI_HOOKS_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize hook detection system */
void anti_hooks_init(void);

/* Check for active hooks in a function (by examining prologue bytes) */
int has_function_hooks(const void* func_ptr, size_t sample_size);

/* Verify IAT integrity by CRC */
int iat_integrity_ok(HMODULE hmod);

/* Detect debugger/hook framework markers */
int has_debugger_markers(void);

/* Complete anti-hook scan: return 1 = clean, 0 = compromised */
int anti_hooks_scan(void);

#ifdef __cplusplus
}
#endif

#endif /* LOADER_ANTI_HOOKS_H */
