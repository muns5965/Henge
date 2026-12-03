/* G7 TURNIP VARIANT ONLY. See host/vk_turnip.h. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include "adrenotools/driver.h"
#include "vk_turnip.h"

extern const char *const g7_vk_names[];
extern const unsigned g7_vk_count;
extern void *g7_vk_tbl[];

#define DRV_NAME "libvulkan_freedreno.so"        /* Mesa 26.0.0: Adreno 6xx/7xx (Tab S8) */
#define DRV_NAME_A8 "libvulkan_freedreno_a8.so"  /* Mesa main + A8xx stack: Adreno 8xx (S26 Ultra), experimental */

static void set_why(char *w, unsigned n, const char *fmt, const char *a) { if (w && n) snprintf(w, n, fmt, a ? a : ""); }

/* An external driver the person chose in the app: file name "ext-" + 12 lower-case hex digits + ".so" (the app derives it from the file's SHA-256), stored in the app's private
   folder named by G7_TURNIP_EXT_DIR. The runner checks everything again: absolute path without "..", a regular file (not a link) of a sane size that starts with an ELF header. */
static int ext_name_ok(const char *d)
{
    if (strncmp(d, "ext-", 4) != 0 || strlen(d) != 4 + 12 + 3 || strcmp(d + 16, ".so") != 0) return 0;
    for (int i = 4; i < 16; i++) if (!((d[i] >= '0' && d[i] <= '9') || (d[i] >= 'a' && d[i] <= 'f'))) return 0;
    return 1;
}

static int ext_dir_check(const char *dir, const char *drv, char *why, unsigned why_sz)
{
    if (!dir || dir[0] != '/' || strstr(dir, "..") || strlen(dir) > PATH_MAX - 40) { set_why(why, why_sz, "external driver folder not allowed: %s", dir); return -5; }
    char p[PATH_MAX + 64]; snprintf(p, sizeof p, "%s/%s", dir, drv);
    struct stat st;
    if (lstat(p, &st) != 0 || !S_ISREG(st.st_mode)) { set_why(why, why_sz, "external driver is not a regular file: %s", drv); return -2; }
    if (st.st_size < 4096 || st.st_size > (off_t)256 * 1024 * 1024) { set_why(why, why_sz, "external driver has an odd size: %s", drv); return -5; }
    unsigned char h[20] = {0}; FILE *f = fopen(p, "rb");
    if (!f) { set_why(why, why_sz, "cannot open external driver: %s", drv); return -2; }
    size_t r = fread(h, 1, sizeof h, f); fclose(f);
    /* ELF magic, 64-bit, little endian, shared object, AArch64 (183) */
    if (r < sizeof h || memcmp(h, "\177ELF", 4) != 0 || h[4] != 2 || h[5] != 1 || h[16] != 3 || h[18] != 183) { set_why(why, why_sz, "external driver is not an AArch64 shared library: %s", drv); return -5; }
    return 0;
}

int hv_turnip_init(const char *drv, char *why, unsigned why_sz)
{
    if (!drv || !*drv) drv = DRV_NAME;
    int ext = ext_name_ok(drv);
    if (!ext && strcmp(drv, DRV_NAME) != 0 && strcmp(drv, DRV_NAME_A8) != 0) { set_why(why, why_sz, "driver name not allowed: %s", drv); return -5; }
    char self[PATH_MAX], dir[PATH_MAX + 2], p[PATH_MAX + 64];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0) { set_why(why, why_sz, "cannot read /proc/self/exe", NULL); return -1; }
    self[n] = 0;
    char *sl = strrchr(self, '/');
    if (!sl) { set_why(why, why_sz, "odd executable path %s", self); return -1; }
    *sl = 0;
    snprintf(dir, sizeof dir, "%s/", self);
    char edir[PATH_MAX + 2]; const char *cdir = dir;
    if (ext) {
        const char *e = getenv("G7_TURNIP_EXT_DIR");
        int rc = ext_dir_check(e, drv, why, why_sz); if (rc) return rc;
        snprintf(edir, sizeof edir, "%s/", e); cdir = edir;
    }
    /* the driver and all hook libraries sit next to this executable (the APK is packaged with extracted native libraries); an external driver sits in its own folder */
    const char *const need[] = { ext ? "libhook_impl.so" : drv, "libhook_impl.so", "libmain_hook.so", NULL };
    for (int i = 0; need[i]; i++) {
        snprintf(p, sizeof p, "%s%s", dir, need[i]);
        if (access(p, R_OK) != 0) { set_why(why, why_sz, "missing next to the runner: %s", need[i]); return -2; }
    }
    void *h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, NULL, dir, cdir, drv, NULL, NULL);
    if (!h) { set_why(why, why_sz, "adrenotools_open_libvulkan returned NULL (%s)", dlerror()); return -3; }
    unsigned missing = 0; char first[64] = "";
    for (unsigned i = 0; i < g7_vk_count; i++) {
        g7_vk_tbl[i] = dlsym(h, g7_vk_names[i]);
        if (!g7_vk_tbl[i]) { if (!missing) snprintf(first, sizeof first, "%s", g7_vk_names[i]); missing++; }
    }
    printf("g7-turnip: driver %s%s loaded through libadrenotools%s; %u of %u Vulkan entry points resolved from it\n", cdir, drv, ext ? " (EXTERNAL driver chosen by the person)" : "", g7_vk_count - missing, g7_vk_count);
    if (missing) { set_why(why, why_sz, "entry point(s) not found in the custom loader, first: %s", first); return -4; }
    return 0;
}

#ifndef G7_STYPE_DRLR_FEATURES
#define G7_STYPE_DRLR_FEATURES 1000232000
#endif
typedef struct { VkStructureType sType; void *pNext; VkBool32 dynamicRenderingLocalRead; } g7_drlr_t;

#ifndef G7_DRIVER_ID_MESA_TURNIP
#define G7_DRIVER_ID_MESA_TURNIP 18   /* VK_DRIVER_ID_MESA_TURNIP */
#endif

/* Which Vulkan driver files are really mapped into this process: the answer to "did the system driver win the SONAME race" (a custom driver can be silently replaced by the system one). Prints each distinct path once. */
static void print_mapped_drivers(void)
{
    FILE *f = fopen("/proc/self/maps", "r"); if (!f) { printf("g7-turnip: mapped-drivers: /proc/self/maps unreadable\n"); return; }
    char line[1024], seen[8][512]; int ns = 0, sys = 0, ours = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = strchr(line, '/'); if (!p) continue;
        size_t L = strlen(p); while (L && (p[L - 1] == '\n' || p[L - 1] == ' ')) p[--L] = 0;
        int is_sys = strstr(p, "vulkan.adreno") != NULL || strstr(p, "libvulkan_adreno") != NULL || strstr(p, "/vendor/lib64/hw/vulkan.") != NULL;
        int is_our = strstr(p, "libvulkan_freedreno") != NULL || strstr(p, "/ext-") != NULL;
        if (!is_sys && !is_our) continue;
        int dup = 0; for (int i = 0; i < ns; i++) if (!strcmp(seen[i], p)) dup = 1;
        if (dup || ns >= 8) continue;
        snprintf(seen[ns++], sizeof seen[0], "%s", p); if (is_sys) sys = 1; if (is_our) ours = 1;
        printf("g7-turnip: mapped-driver %s: %s\n", is_sys ? "SYSTEM" : "chosen", p);
    }
    fclose(f);
    printf("g7-turnip: mapped-drivers summary: chosen=%d system=%d%s\n", ours, sys, sys ? " (a system Vulkan driver file is mapped too: check driverID above; the custom one must be the one answering)" : "");
}

int hv_turnip_probe(void)
{
    VkApplicationInfo ai = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "g7-turnip-probe", .apiVersion = VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai };
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = vkCreateInstance(&ici, NULL, &inst);
    if (r != VK_SUCCESS) { printf("g7-turnip: probe vkCreateInstance failed vk=%d\n", (int)r); return -1; }
    uint32_t np = 0;
    vkEnumeratePhysicalDevices(inst, &np, NULL);
    printf("g7-turnip: vkEnumeratePhysicalDevices count=%u\n", np);
    if (np == 0) {   /* say WHY as far as the process can tell: the kernel node a Turnip KGSL driver must open */
        static const char *const nodes[] = { "/dev/kgsl-3d0", "/dev/kgsl", NULL };
        for (int i = 0; nodes[i]; i++) { int fd = open(nodes[i], O_RDWR | O_CLOEXEC); printf("g7-turnip: open(%s) -> %s%s\n", nodes[i], fd >= 0 ? "ok" : "errno ", fd >= 0 ? "" : strerror(errno)); if (fd >= 0) close(fd); }
    }
    printf("g7-turnip: physical devices: %u\n", np);
    if (np > 4) np = 4;
    VkPhysicalDevice pd[4];
    int probed = 0, is_tu = 0;
    if (np && vkEnumeratePhysicalDevices(inst, &np, pd) >= 0) {
        for (uint32_t d = 0; d < np; d++) {
            VkPhysicalDeviceDriverProperties drv = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
            VkPhysicalDeviceSubgroupProperties sg = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, .pNext = &drv };
            VkPhysicalDeviceProperties2 pr = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sg };
            vkGetPhysicalDeviceProperties2(pd[d], &pr);
            printf("g7-turnip: dev%u name='%s' api=%u.%u.%u driverVersion=0x%x\n", d, pr.properties.deviceName, VK_VERSION_MAJOR(pr.properties.apiVersion), VK_VERSION_MINOR(pr.properties.apiVersion), VK_VERSION_PATCH(pr.properties.apiVersion), pr.properties.driverVersion);
            int tu_id = (int)drv.driverID == G7_DRIVER_ID_MESA_TURNIP;
            printf("g7-turnip: dev%u IS_MESA_TURNIP=%d (driverID must be %d; a device name alone proves nothing)\n", d, tu_id, G7_DRIVER_ID_MESA_TURNIP);
            if (tu_id) is_tu = 1;
            printf("g7-turnip: dev%u driverName='%s' driverID=%d driverInfo='%s'\n", d, drv.driverName, (int)drv.driverID, drv.driverInfo);
            printf("g7-turnip: dev%u subgroup size=%u stages=0x%x ops=0x%x\n", d, sg.subgroupSize, (unsigned)sg.supportedStages, (unsigned)sg.supportedOperations);
            g7_drlr_t lr = { .sType = G7_STYPE_DRLR_FEATURES };
            VkPhysicalDeviceVulkan13Features f13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &lr };
            VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &f13 };
            VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
            vkGetPhysicalDeviceFeatures2(pd[d], &f2);
            printf("g7-turnip: dev%u features shaderInt64=%u shaderFloat16=%u shaderInt8=%u dynamicRendering=%u dynamicRenderingLocalRead=%u synchronization2=%u storageImageExtendedFormats=%u\n", d,
                   f2.features.shaderInt64, f12.shaderFloat16, f12.shaderInt8, f13.dynamicRendering, lr.dynamicRenderingLocalRead, f13.synchronization2, f2.features.shaderStorageImageExtendedFormats);
            static const VkFormat fm[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT };
            for (unsigned i = 0; i < sizeof fm / sizeof fm[0]; i++) {
                VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(pd[d], fm[i], &fp);
                printf("g7-turnip: dev%u format %d optimal=0x%x (storage=%d sampled=%d color_att=%d)\n", d, (int)fm[i], (unsigned)fp.optimalTilingFeatures,
                       !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT), !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT), !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT));
            }
            uint32_t ne = 0; vkEnumerateDeviceExtensionProperties(pd[d], NULL, &ne, NULL);
            VkExtensionProperties *ep = ne ? calloc(ne, sizeof *ep) : NULL;
            if (ep && vkEnumerateDeviceExtensionProperties(pd[d], NULL, &ne, ep) >= 0) {
                static const char *const want[] = { "VK_KHR_dynamic_rendering", "VK_KHR_dynamic_rendering_local_read", "VK_EXT_rasterization_order_attachment_access", "VK_KHR_synchronization2",
                    "VK_KHR_shader_float16_int8", "VK_KHR_16bit_storage", "VK_KHR_pipeline_executable_properties", "VK_EXT_subgroup_size_control", "VK_KHR_shader_subgroup_extended_types", NULL };
                printf("g7-turnip: dev%u device extensions: %u", d, ne);
                for (int w = 0; want[w]; w++) { int has = 0; for (uint32_t k = 0; k < ne; k++) if (!strcmp(ep[k].extensionName, want[w])) has = 1; printf(" %s=%d", want[w] + 3, has); }
                printf("\n");
            }
            free(ep);
            probed++;
        }
    }
    print_mapped_drivers();
    vkDestroyInstance(inst, NULL);
    fflush(stdout);
    if (probed && !is_tu) { printf("g7-turnip: probe FAILED: no physical device reports driverID MESA_TURNIP; this is NOT the Turnip driver\n"); return -3; }
    return probed ? 0 : -2;
}
