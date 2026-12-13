/* loader_strings.h - Encrypted string table for Phase 2 obfuscation
 *
 * All sensitive strings (URLs, file paths, registry keys, error messages) are 
 * AES-encrypted at compile time and decrypted on first use. String table is 
 * stored in a separate section with no plaintext copies.
 *
 * Usage:
 *   const char* url = STR(STR_API_ENDPOINT);  // Returns decrypted string
 *   const char* key = STR(STR_REGISTRY_KEY);
 *
 * Each call checks if string is cached; subsequent calls return cached copy.
 * On module unload, the cache is zeroed.
 */

#ifndef LOADER_STRINGS_H
#define LOADER_STRINGS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* String IDs (compile-time enum) */
enum {
    STR_API_ENDPOINT,           /* /api/keyauth/client-verify */
    STR_API_HOST,               /* tickets.thenexus.cc */
    STR_REGISTRY_HECI,          /* SYSTEM\CurrentControlSet\Control\DeviceGuard\... */
    STR_REGISTRY_CI,            /* SYSTEM\CurrentControlSet\Control\CI\Config */
    STR_REGISTRY_VULNERABLE,    /* VulnerableDriverBlocklistEnable */
    STR_GAME_WINDOW_CLASS,      /* UnityWndClass */
    STR_GAME_EXE,               /* ROB RUN.exe */
    STR_LOADER_EXE,             /* RobRunPort.exe */
    STR_MENU_WINDOW_CLASS,      /* NxWnd */
    STR_LOADER_INI,             /* Nexus.ini */
    STR_KEY_FILE,               /* key.txt */
    STR_ID_FILE,                /* id.txt */
    STR_INSTALL_ATTEMPTS,       /* install_attempts.txt */
    STR_GAME_WAITING,           /* waiting for ROB RUN... */
    STR_GAME_RUNNING,           /* Game already running */
    STR_MENU_INSERT,            /* INSERT - Toggle overlay */
    STR_MENU_F1,                /* F1 - Toggle menu */
    STR_MENU_END,               /* END - Quit overlay */
    STR_PRESS_ANY_KEY,          /* Press any key to close */
    STR_LOADER_VERSION,         /* ROB RUN Loader v%s */
    STR_ERROR_KEY_NOT_CONFIG,   /* ERROR: Signature key not configured */
    STR_ERROR_ATTACH_FAILED,    /* Failed to attach to process */
    STR_STATUS_MAINTENANCE,     /* Maintenance */
    STR_STATUS_INVALID_KEY,     /* Invalid licence key */
    STR_STATUS_HWID_MISMATCH,   /* HWID mismatch */
    STR_CMD_MOVE,               /* move /y " */
    STR_CMD_REDIRECT,           /* >nul 2>&1 */
    
    STR_COUNT                   /* Must be last */
};

/* Initialize string table (call once at startup) */
void str_init(void);

/* Get decrypted string by ID; returns cached or decrypts on first access */
const char* str_get(int id);

/* Free all cached strings and zero memory (call before unload) */
void str_free(void);

#ifdef __cplusplus
}
#endif

#endif /* LOADER_STRINGS_H */
