#include <psp2/kernel/processmgr.h>
#include "app.h"

/* userland heap for malloc: article text, one or two decompressed ZIM clusters, tile PNG buffers */
int _newlib_heap_size_user = 160 * 1024 * 1024;

int main(void) {
    app_run();
    sceKernelExitProcess(0);
    return 0;
}
