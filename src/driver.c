// Roschel Mali Driver: the way in. An emulator loads this library as its custom Vulkan driver; it opens the phone's own Arm driver and stands in front of it.
// Handles are the Arm driver's own, never wrapped, so everything that is not watched or changed goes straight through.
//   ROSCHEL_STOCK=<path>  the driver to open instead of the phone's (tests)
#include "hal.h"
#include "roschel.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#define EXPORT __attribute__((visibility("default")))
EXPORT extern hal_module HMI;

static struct {
    void *lib;
    hal_device *hal;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkEnumerateInstanceExtensionProperties exts;
    PFN_vkCreateInstance create;
} stock;

static int open_one(const char *path) {
    void *lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) { log_line("stock driver: %s", dlerror()); return 0; }
    hal_module *m = dlsym(lib, "HMI");
    if (m == &HMI) return 0;   // this library itself
    if (m && m->tag == HAL_MODULE_TAG && m->id && !strcmp(m->id, "vulkan") && m->methods && m->methods->open) {
        hal_device *d = NULL;
        if (m->methods->open(m, "vk0", &d) || !d || !d->GetInstanceProcAddr || !d->CreateInstance) { log_line("stock driver: %s did not open", path); return 0; }
        stock.hal = d; stock.gipa = d->GetInstanceProcAddr; stock.create = d->CreateInstance; stock.exts = d->EnumerateInstanceExtensionProperties;
    } else {   // a desktop driver, or one without the HAL entry
        stock.gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr");
        if (!stock.gipa) { log_line("stock driver: %s has no Vulkan entry", path); return 0; }
        stock.create = (PFN_vkCreateInstance)stock.gipa(NULL, "vkCreateInstance");
        stock.exts = (PFN_vkEnumerateInstanceExtensionProperties)stock.gipa(NULL, "vkEnumerateInstanceExtensionProperties");
        if (!stock.create || !stock.exts) return 0;
    }
    stock.lib = lib;
    log_line("stock driver: %s", path);
    return 1;
}

static void open_stock(void) {
    log_line(ROSCHEL_NAME " " ROSCHEL_VERSION);
    const char *e = getenv("ROSCHEL_STOCK");
    if (e && *e) { open_one(e); return; }
#ifdef __ANDROID__
    static const char *const props[] = {"ro.hardware.vulkan", "ro.board.platform", "ro.hardware"};
    char p[256], v[PROP_VALUE_MAX];
    for (unsigned i = 0; i < 3; i++)
        if (__system_property_get(props[i], v) > 0) { snprintf(p, sizeof p, "/vendor/lib64/hw/vulkan.%s.so", v); if (open_one(p)) return; }
    static const char *const known[] = {"/vendor/lib64/hw/vulkan.mali.so", "/vendor/lib64/hw/vulkan.mt6897.so", "/vendor/lib64/egl/libGLES_mali.so"};
    for (unsigned i = 0; i < 3; i++) if (open_one(known[i])) return;
#endif
    log_line("no stock driver could be opened: Vulkan is not available");
    log_open();
}
static int ready(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, open_stock);
    return stock.lib != NULL;
}

static VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    if (!ready()) return VK_ERROR_INITIALIZATION_FAILED;
    const VkApplicationInfo *ai = ci->pApplicationInfo;
    if (ai) log_line("app: %s, engine: %s, Vulkan %u.%u", ai->pApplicationName ? ai->pApplicationName : "-", ai->pEngineName ? ai->pEngineName : "-",
                     VK_API_VERSION_MAJOR(ai->apiVersion), VK_API_VERSION_MINOR(ai->apiVersion));
    VkResult r = stock.create(ci, a, out);
    // the GPU's own name for the log, also when the app never asks for it
    PFN_vkVoidFunction f = r >= 0 ? stock.gipa(*out, "vkGetPhysicalDeviceProperties") : NULL;
    if (f) watch("vkGetPhysicalDeviceProperties", f);
    if (r < 0) log_line("FAILED vkCreateInstance: %d", r);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL instance_exts(const char *layer, uint32_t *n, VkExtensionProperties *p) {
    return ready() ? stock.exts(layer, n, p) : VK_ERROR_INITIALIZATION_FAILED;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL gipa(VkInstance i, const char *name) {
    if (!name || !ready()) return NULL;
    if (!strcmp(name, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)gipa;
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)create_instance;
    if (!strcmp(name, "vkEnumerateInstanceExtensionProperties")) return (PFN_vkVoidFunction)instance_exts;
    PFN_vkVoidFunction f = stock.gipa(i, name);
    return f ? watch(name, f) : NULL;
}

// Android's Vulkan loader, and the emulators that load a driver through it (libadrenotools)
static int hal_close(hal_device *d) { (void)d; return 0; }
static int hal_open(const hal_module *m, const char *id, hal_device **out) {
    static hal_device d;
    if (!out || !id || strcmp(id, "vk0")) return -22;
    if (!ready()) return -19;
    d = (hal_device){.tag = HAL_DEVICE_TAG, .version = HAL_VULKAN_DEVICE_0_1, .module = (hal_module *)m, .close = hal_close,
                     .EnumerateInstanceExtensionProperties = instance_exts, .CreateInstance = create_instance, .GetInstanceProcAddr = gipa};
    *out = &d;
    return 0;
}
static hal_methods methods = {hal_open};
EXPORT hal_module HMI = {.tag = HAL_MODULE_TAG, .module_api = HAL_VULKAN_MODULE_0_1, .hal_api = HAL_API_1_0, .id = "vulkan", .name = ROSCHEL_NAME,
                         .author = "Alan Roschel", .methods = &methods};

// Programs that open the driver without Android's loader
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance i, const char *name) { return gipa(i, name); }
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t *v) {
    if (!ready()) return VK_ERROR_INITIALIZATION_FAILED;
    if (*v > 5) *v = 5;
    VkResult (VKAPI_PTR *f)(uint32_t *) = (VkResult (VKAPI_PTR *)(uint32_t *))dlsym(stock.lib, "vk_icdNegotiateLoaderICDInterfaceVersion");
    return f ? f(v) : VK_SUCCESS;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetPhysicalDeviceProcAddr(VkInstance i, const char *name) {
    if (!ready()) return NULL;
    PFN_vkGetInstanceProcAddr f = (PFN_vkGetInstanceProcAddr)dlsym(stock.lib, "vk_icdGetPhysicalDeviceProcAddr");
    PFN_vkVoidFunction p = f ? f(i, name) : NULL;
    return p ? watch(name, p) : NULL;
}
