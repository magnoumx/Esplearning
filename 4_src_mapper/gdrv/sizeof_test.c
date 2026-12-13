#include <stdio.h>
#include <windows.h>
#pragma pack(push, 1)
typedef struct {
    unsigned long  pid;
    unsigned long  pad1;
    unsigned long long address;
    unsigned long long address2;
    void*          process;
    unsigned long long size;
    int            new_protection;
    int            old_protection;
    void*          buffer;
    void*          peb;
    unsigned char  apc_state[0x50];
} CMD_DATA;
typedef struct {
    unsigned long  type;
    unsigned long  pad;
    CMD_DATA       data;
    int            completed;
    unsigned long  pad2;
    unsigned long long timestamp;
    long           status;
    unsigned long  pad3;
} ORELIA_COMMAND;
#pragma pack(pop)
int main(void) {
    printf("CMD_DATA: %zu\n", sizeof(CMD_DATA));
    printf("ORELIA_COMMAND: %zu\n", sizeof(ORELIA_COMMAND));
    printf("offset of data: %zu\n", offsetof(ORELIA_COMMAND, data));
    printf("offset of completed: %zu\n", offsetof(ORELIA_COMMAND, completed));
    printf("offset of status: %zu\n", offsetof(ORELIA_COMMAND, status));
    return 0;
}
