/* G7 TURNIP VARIANT OF THE GPU COMPAT PROBE (-DHV_WITH_TURNIP build only; see tools/gpucompat-turnip-build.sh).
   tools/gpu-compat/gpucompat.c of libapplegfx-vulkan is compiled with -Dmain=gc_main (no lagfx code in it); this file is the real main: it routes every Vulkan call to Mesa Turnip through
   libadrenotools (the same generated stubs and host/vk_turnip.c as the VM runner), then runs the probe unchanged. The driver file name comes from G7_TURNIP_DRIVER and is validated again
   by hv_turnip_init (two fixed names). A failure is a failure: no fallback to the system driver. */
#include "vk_turnip.h"
#include <stdio.h>
#include <stdlib.h>

int gc_main(int argc, char **argv);

int main(int argc, char **argv) {
    char why[256] = "";
    const char *drv = getenv("G7_TURNIP_DRIVER");
    int r = hv_turnip_init(drv, why, sizeof why);
    if (r != 0) { printf("g7-turnip: GPUCOMPAT TURNIP INIT FAILED (%d): %s\n", r, why); return 2; }
    printf("g7-gpucompat-driver: %s (Mesa Turnip through libadrenotools)\n", drv && *drv ? drv : "libvulkan_freedreno.so");
    return gc_main(argc, argv);
}
