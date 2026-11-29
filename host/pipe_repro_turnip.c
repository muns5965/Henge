/* G7 TURNIP VARIANT OF THE NO-VM PIPELINE REPRO TOOL (-DHV_WITH_TURNIP build only; see tools/pipe-repro-turnip-build.sh).
   examples/pipeline-repro.c of libapplegfx-vulkan is compiled with -Dmain=lagfx_repro_main; this file is the real main: it routes every Vulkan call of the library to Mesa Turnip through
   libadrenotools (the same generated stubs and host/vk_turnip.c as the VM runner), then runs the repro unchanged. The driver file name comes from G7_TURNIP_DRIVER and is validated again by
   hv_turnip_init (two fixed names). A failure is a failure: no fallback to the system driver. */
#include "vk_turnip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int lagfx_repro_main(int argc, char **argv);

int main(int argc, char **argv) {
    char why[256] = "";
    const char *drv = getenv("G7_TURNIP_DRIVER");
    int r = hv_turnip_init(drv, why, sizeof why);
    if (r != 0) { printf("g7-turnip: PIPELINE REPRO TURNIP INIT FAILED (%d): %s\n", r, why); return 2; }
    int list_only = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--list-rows")) list_only = 1;
    if (!list_only) {   /* the device lines (name, driverID 18 = Mesa Turnip, features) belong in the report of a real run; the row listing stays machine-readable */
        if (hv_turnip_probe() != 0) { printf("g7-turnip: PIPELINE REPRO TURNIP PROBE FAILED\n"); return 2; }
    }
    printf("g7-pipelinerepro-driver: %s (Mesa Turnip through libadrenotools)\n", drv && *drv ? drv : "libvulkan_freedreno.so");
    return lagfx_repro_main(argc, argv);
}
