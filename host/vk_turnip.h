/* G7 TURNIP VARIANT ONLY (-DHV_WITH_TURNIP): routes every Vulkan call of libapplegfx-vulkan to the Mesa Turnip driver through libadrenotools.
   host/vk_turnip.c fills the jump table behind the generated stubs (tools/gen-vk-stubs.py). Nothing here is compiled into the normal runners. */
#ifndef HV_VK_TURNIP_H
#define HV_VK_TURNIP_H
/* Loads libvulkan_freedreno.so from the directory of this executable (the app's native library directory) and fills the stub table.
   Returns 0 on success; otherwise a negative code and a one-line reason in why. NO fallback to the system driver: a failure is a failure. */
/* drv: file name of the driver next to the runner; NULL = the default. Only the two names in vk_turnip.c are accepted (anything else is refused, never loaded). */
int hv_turnip_init(const char *drv, char *why, unsigned why_sz);
/* Prints "g7-turnip:" lines to stdout: api version, driverName/driverID/driverInfo, features and extensions the renderer paths depend on. Returns 0 if a device was probed. */
int hv_turnip_probe(void);
#endif
