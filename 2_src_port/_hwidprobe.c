#include <stdio.h>
#include "rr_hwid_v2.h"
int main(void){ char b[64]={0}; int r=rr_hwid_v2_get(b,sizeof b); printf("r=%d hwid=[%s]\n", r, b); return 0; }
