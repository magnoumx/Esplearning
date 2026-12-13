#include <windows.h>
#include <stdio.h>
int main() {
    freopen("C:\\Users\\om466\\map_now.log","w",stdout);
    setvbuf(stdout,NULL,_IONBF,0);
    // Just exec nxmap from 1_run
    char cmd[512];
    sprintf(cmd, "C:\\podkladka\\podkladka\\1_run\\nxmap.exe kernel-mode.sys");
    printf("Running: %s\n", cmd);
    fflush(stdout);
    int rc = system(cmd); // inherits our stdout
    printf("Exit code: %d\n", rc);
    return rc;
}
