/* loader_session.c - Session token binding implementation */

#include "loader_session.h"
#include <windows.h>
#include <string.h>
#include <stdio.h>

/* Generate session token */
void session_token_generate(SessionToken* out) {
    if (!out) return;
    
    memset(out, 0, sizeof(*out));
    
    /* Random token from system time + process info */
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    out->token = ft.dwLowDateTime ^ ft.dwHighDateTime;
    
    /* Loader base address */
    out->loader_base = (uint32_t)GetModuleHandleA(NULL);
    
    /* Overlay PID (will be filled by caller after process spawn) */
    out->overlay_pid = 0;
    
    /* Timestamp */
    out->timestamp = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

/* Validate session (overlay checks loader base + PID match) */
int session_token_validate(const SessionToken* token) {
    if (!token) return 0;
    
    /* Get loader base from overlay's perspective */
    HMODULE self = GetModuleHandleA(NULL);
    uint32_t actual_base = (uint32_t)self;
    
    /* Base should match (slight address ASLR variation acceptable) */
    if ((actual_base ^ token->loader_base) > 0x10000) return 0;
    
    /* PID should match current process */
    if (token->overlay_pid != GetCurrentProcessId() && token->overlay_pid != 0) {
        return 0;
    }
    
    return 1;
}

/* Encode as hex: "token,base,pid,timestamp" */
int session_token_encode(const SessionToken* token, char* out, size_t out_len) {
    if (!token || !out || out_len < 48) return 0;
    
    int len = snprintf(out, out_len, "%08X,%08X,%08X,%016llX",
                      token->token,
                      token->loader_base,
                      token->overlay_pid,
                      (unsigned long long)token->timestamp);
    
    return len > 0 && len < (int)out_len ? 1 : 0;
}

/* Decode from hex */
int session_token_decode(const char* hex, SessionToken* out) {
    if (!hex || !out) return 0;
    
    return sscanf(hex, "%X,%X,%X,%llX",
                 &out->token,
                 &out->loader_base,
                 &out->overlay_pid,
                 (unsigned long long*)&out->timestamp) == 4 ? 1 : 0;
}
