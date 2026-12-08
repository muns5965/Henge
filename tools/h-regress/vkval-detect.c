/* Runtime detection that VK_LAYER_KHRONOS_validation is really loaded and delivering messages.
 * Exit: 0 ACTIVE (a deliberate invalid vkCreateBuffer produced a validation message), 2 ABSENT (layer not enumerated),
 *       3 PRESENT-BUT-SILENT (listed, instance created with it, but the deliberate error produced no message), 4 no Vulkan/device.
 * Usage: vkval-detect   (uses whatever ICD the loader finds; set VK_DRIVER_FILES for lavapipe) */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static int g_msgs;
static VKAPI_ATTR VkBool32 VKAPI_CALL cb(VkDebugUtilsMessageSeverityFlagBitsEXT s, VkDebugUtilsMessageTypeFlagsEXT t,
                                         const VkDebugUtilsMessengerCallbackDataEXT *d, void *u) {
    (void)u; (void)s; if (t & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) { g_msgs++; printf("  validation msg: %.140s\n", d->pMessage); }
    return VK_FALSE;
}
int main(void) {
    uint32_t n = 0; vkEnumerateInstanceLayerProperties(&n, NULL);
    VkLayerProperties *lp = calloc(n ? n : 1, sizeof *lp); vkEnumerateInstanceLayerProperties(&n, lp);
    int found = 0;
    for (uint32_t i = 0; i < n; i++) if (!strcmp(lp[i].layerName, "VK_LAYER_KHRONOS_validation")) {
        found = 1; printf("layer listed: VK_LAYER_KHRONOS_validation spec %u.%u.%u impl %u\n", VK_VERSION_MAJOR(lp[i].specVersion), VK_VERSION_MINOR(lp[i].specVersion), VK_VERSION_PATCH(lp[i].specVersion), lp[i].implementationVersion);
    }
    if (!found) { printf("validation layer ABSENT (%u layers enumerated, VK_LAYER_KHRONOS_validation not among them)\n", n); return 2; }
    const char *layers[] = {"VK_LAYER_KHRONOS_validation"}, *exts[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
    VkApplicationInfo ai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1};
    VkDebugUtilsMessengerCreateInfoEXT mi = {.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT, .pfnUserCallback = cb};
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai,
        .enabledLayerCount = 1, .ppEnabledLayerNames = layers, .enabledExtensionCount = 1, .ppEnabledExtensionNames = exts};
    VkInstance inst; if (vkCreateInstance(&ci, NULL, &inst) != VK_SUCCESS) { printf("vkCreateInstance with the layer failed -> layer ABSENT/unusable\n"); return 2; }
    PFN_vkCreateDebugUtilsMessengerEXT cm = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkCreateDebugUtilsMessengerEXT");
    VkDebugUtilsMessengerEXT mess = VK_NULL_HANDLE; if (cm) cm(inst, &mi, NULL, &mess);
    uint32_t pn = 1; VkPhysicalDevice pd; vkEnumeratePhysicalDevices(inst, &pn, &pd);
    if (!pn) { printf("no physical device (set VK_DRIVER_FILES=/opt/lavapipe/lvp_icd.json)\n"); return 4; }
    float pr = 1; VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr};
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi};
    VkDevice dev; if (vkCreateDevice(pd, &di, NULL, &dev) != VK_SUCCESS) { printf("vkCreateDevice failed\n"); return 4; }
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 0, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT}; /* size 0 is invalid */
    VkBuffer b = VK_NULL_HANDLE; vkCreateBuffer(dev, &bi, NULL, &b);
    if (b) vkDestroyBuffer(dev, b, NULL);
    vkDestroyDevice(dev, NULL);
    { PFN_vkDestroyDebugUtilsMessengerEXT dm = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkDestroyDebugUtilsMessengerEXT"); if (dm && mess) dm(inst, mess, NULL); }
    vkDestroyInstance(inst, NULL);
    if (g_msgs > 0) { printf("validation layer ACTIVE (deliberate error produced %d message(s))\n", g_msgs); return 0; }
    printf("validation layer PRESENT-BUT-SILENT (listed, but a deliberate error produced no message)\n"); return 3;
}
