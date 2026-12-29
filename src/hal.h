// The part of Android's Vulkan HAL a driver has to provide: the memory layout of hardware/hardware.h and hardware/hwvulkan.h, which the NDK does not ship.
// 64-bit only.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>

#define HAL_TAG(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define HAL_MODULE_TAG HAL_TAG('H', 'W', 'M', 'T')
#define HAL_DEVICE_TAG HAL_TAG('H', 'W', 'D', 'T')
#define HAL_API_1_0 0x0100          // HARDWARE_HAL_API_VERSION
#define HAL_VULKAN_MODULE_0_1 0x0001   // HWVULKAN_MODULE_API_VERSION_0_1
#define HAL_VULKAN_DEVICE_0_1 0x00010000u   // HWVULKAN_DEVICE_API_VERSION_0_1

struct hal_module; struct hal_device;
typedef struct { int (*open)(const struct hal_module *, const char *id, struct hal_device **); } hal_methods;
typedef struct hal_module {
    uint32_t tag; uint16_t module_api, hal_api;
    const char *id, *name, *author;
    hal_methods *methods;
    void *dso;
    uint64_t reserved[25];
} hal_module;
typedef struct hal_device {
    uint32_t tag, version;
    hal_module *module;
    uint64_t reserved[12];
    int (*close)(struct hal_device *);
    PFN_vkEnumerateInstanceExtensionProperties EnumerateInstanceExtensionProperties;
    PFN_vkCreateInstance CreateInstance;
    PFN_vkGetInstanceProcAddr GetInstanceProcAddr;
} hal_device;
_Static_assert(sizeof(hal_module) == 248, "hw_module_t");
_Static_assert(offsetof(hal_device, EnumerateInstanceExtensionProperties) == 120, "hw_device_t");
