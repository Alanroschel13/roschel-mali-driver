// Loads a driver the way Android's Vulkan loader does (the HMI symbol), or a desktop driver directly, draws, presents, and prints a hash of the picture.
//   t_draw <driver.so> [frames]
#include "../src/hal.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "tri_vert.h"
#include "tri_frag.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define OK(x) CHECK((x) == VK_SUCCESS)
#define N 64
static PFN_vkGetInstanceProcAddr gipa; static VkInstance in; static PFN_vkGetDeviceProcAddr gdpa; static VkDevice dev;
#define I(fn) PFN_##fn fn = (PFN_##fn)gipa(in, #fn); CHECK(fn);
#define D(fn) PFN_##fn fn = (PFN_##fn)gdpa(dev, #fn); CHECK(fn);
int main(int argc, char **argv) {
    CHECK(argc > 1); int frames = argc > 2 ? atoi(argv[2]) : 3;
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); if (!lib) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    PFN_vkCreateInstance create; hal_module *m = dlsym(lib, "HMI");
    if (m) {
        CHECK(m->tag == HAL_MODULE_TAG && m->hal_api == HAL_API_1_0 && m->module_api == HAL_VULKAN_MODULE_0_1 && !strcmp(m->id, "vulkan"));
        hal_device *h = NULL; CHECK(!m->methods->open(m, "vk0", &h)); CHECK(h->tag == HAL_DEVICE_TAG && h->version == HAL_VULKAN_DEVICE_0_1);
        uint32_t n = 0; OK(h->EnumerateInstanceExtensionProperties(NULL, &n, NULL)); CHECK(n);
        gipa = h->GetInstanceProcAddr; create = h->CreateInstance;
        CHECK(!gipa(NULL, "vkNoSuchFunction"));
    } else { gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr"); CHECK(gipa); create = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance"); }
    const char *ie[] = {"VK_KHR_surface", "VK_EXT_headless_surface"};
    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "t_draw", .apiVersion = VK_API_VERSION_1_3};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai, .enabledExtensionCount = 2, .ppEnabledExtensionNames = ie};
    OK(create(&ici, NULL, &in));
    I(vkEnumeratePhysicalDevices) I(vkGetPhysicalDeviceProperties2) I(vkGetPhysicalDeviceMemoryProperties) I(vkCreateDevice) I(vkGetPhysicalDeviceFormatProperties)
    I(vkCreateHeadlessSurfaceEXT) I(vkGetDeviceProcAddr) gdpa = vkGetDeviceProcAddr;
    uint32_t n = 1; VkPhysicalDevice pd; CHECK(vkEnumeratePhysicalDevices(in, &n, &pd) >= 0 && n);
    VkPhysicalDeviceDriverProperties dp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &dp}; vkGetPhysicalDeviceProperties2(pd, &p2);
    fprintf(stderr, "device: %s | driver: %s | %s | id %d\n", p2.properties.deviceName, dp.driverName, dp.driverInfo, dp.driverID);
    if (m) CHECK(strstr(p2.properties.deviceName, "Roschel") && !strcmp(dp.driverName, "Roschel Mali Driver"));
    VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_BC7_UNORM_BLOCK, &fp);
    float pr = 1; VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr};
    const char *de[] = {"VK_KHR_swapchain"};
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .enabledExtensionCount = 1, .ppEnabledExtensionNames = de};
    OK(vkCreateDevice(pd, &di, NULL, &dev));
    CHECK(!gdpa(dev, "vkNoSuchFunction"));
    D(vkGetDeviceQueue) D(vkCreateImage) D(vkGetImageMemoryRequirements) D(vkAllocateMemory) D(vkBindImageMemory) D(vkCreateImageView) D(vkCreateRenderPass) D(vkCreateFramebuffer)
    D(vkCreateShaderModule) D(vkCreatePipelineLayout) D(vkCreateGraphicsPipelines) D(vkCreateBuffer) D(vkGetBufferMemoryRequirements) D(vkBindBufferMemory) D(vkMapMemory)
    D(vkCreateCommandPool) D(vkAllocateCommandBuffers) D(vkBeginCommandBuffer) D(vkEndCommandBuffer) D(vkCmdBeginRenderPass) D(vkCmdEndRenderPass) D(vkCmdBindPipeline) D(vkCmdDraw)
    D(vkCmdPipelineBarrier) D(vkCmdCopyImageToBuffer) D(vkQueueSubmit) D(vkQueueWaitIdle) D(vkCreateSwapchainKHR) D(vkAcquireNextImageKHR) D(vkGetSwapchainImagesKHR) D(vkQueuePresentKHR)
    D(vkDestroyRenderPass) D(vkCreateSemaphore)
    VkQueue q; vkGetDeviceQueue(dev, 0, 0, &q);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {N, N, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = 1, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_STORAGE_BIT};
    VkImage img; OK(vkCreateImage(dev, &ic, NULL, &img));
    VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = N * N * 4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT}; VkBuffer buf; OK(vkCreateBuffer(dev, &bc, NULL, &buf));
    VkMemoryRequirements r[2]; vkGetImageMemoryRequirements(dev, img, &r[0]); vkGetBufferMemoryRequirements(dev, buf, &r[1]);
    VkDeviceMemory mem[2];
    for (int k = 0; k < 2; k++) {
        uint32_t t = 0; while (!(r[k].memoryTypeBits >> t & 1) || (k && (mp.memoryTypes[t].propertyFlags & 6) != 6)) { t++; CHECK(t < mp.memoryTypeCount); }
        VkMemoryAllocateInfo mi = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = r[k].size, .memoryTypeIndex = t}; OK(vkAllocateMemory(dev, &mi, NULL, &mem[k]));
    }
    OK(vkBindImageMemory(dev, img, mem[0], 0)); OK(vkBindBufferMemory(dev, buf, mem[1], 0));
    uint8_t *map; OK(vkMapMemory(dev, mem[1], 0, VK_WHOLE_SIZE, 0, (void **)&map));
    VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ic.format, .subresourceRange = {1, 0, 1, 0, 1}}; VkImageView v; OK(vkCreateImageView(dev, &vc, NULL, &v));
    VkRenderPass rp[2];
    for (int k = 0; k < 2; k++) {
        VkAttachmentDescription ad = {.format = ic.format, .samples = 1, .loadOp = k ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .initialLayout = k ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = k ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference ar = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; VkSubpassDescription sd = {.colorAttachmentCount = 1, .pColorAttachments = &ar};
        VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ad, .subpassCount = 1, .pSubpasses = &sd}; OK(vkCreateRenderPass(dev, &rc, NULL, &rp[k]));
    }
    VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp[0], .attachmentCount = 1, .pAttachments = &v, .width = N, .height = N, .layers = 1}; VkFramebuffer fb; OK(vkCreateFramebuffer(dev, &fc, NULL, &fb));
    VkShaderModuleCreateInfo sm[2] = {{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof tri_vert, .pCode = tri_vert}, {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof tri_frag, .pCode = tri_frag}};
    VkShaderModule s[2]; OK(vkCreateShaderModule(dev, &sm[0], NULL, &s[0])); OK(vkCreateShaderModule(dev, &sm[1], NULL, &s[1]));
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = s[0], .pName = "main"}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = s[1], .pName = "main"}};
    VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; VkPipelineLayout lay; OK(vkCreatePipelineLayout(dev, &lc, NULL, &lay));
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport vp = {0, 0, N, N, 0, 1}; VkRect2D sc = {{0, 0}, {N, N}};
    VkPipelineViewportStateCreateInfo vs = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1};
    VkPipelineColorBlendAttachmentState ba = {1, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, 0, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, 0, 15};
    VkPipelineColorBlendStateCreateInfo bs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba};
    VkGraphicsPipelineCreateInfo gp = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vs,
        .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &bs, .layout = lay, .renderPass = rp[0]};
    VkPipeline pipe; OK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe));
    VkHeadlessSurfaceCreateInfoEXT hs = {VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT}; VkSurfaceKHR surf; OK(vkCreateHeadlessSurfaceEXT(in, &hs, NULL, &surf));
    VkSwapchainCreateInfoKHR sw = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = surf, .minImageCount = 3, .imageFormat = VK_FORMAT_B8G8R8A8_UNORM, .imageExtent = {N, N}, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT, .preTransform = 1, .compositeAlpha = 1, .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = 1};
    VkSwapchainKHR chain; OK(vkCreateSwapchainKHR(dev, &sw, NULL, &chain));
    uint32_t ns = 8; VkImage si[8]; OK(vkGetSwapchainImagesKHR(dev, chain, &ns, si));
    VkSemaphoreCreateInfo sem = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkSemaphore got; OK(vkCreateSemaphore(dev, &sem, NULL, &got));
    VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT}; VkCommandPool pool; OK(vkCreateCommandPool(dev, &pc, NULL, &pool));
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1}; VkCommandBuffer cb; OK(vkAllocateCommandBuffers(dev, &ca, &cb));
    uint64_t hash = 0;
    for (int f = 0; f < frames; f++) {
        uint32_t idx; CHECK(vkAcquireNextImageKHR(dev, chain, UINT64_MAX, got, VK_NULL_HANDLE, &idx) >= 0);
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; OK(vkBeginCommandBuffer(cb, &bi));
        for (int k = 0; k < 2; k++) {
            VkClearValue cv = {.color = {.float32 = {1, 0, 0.5f, 1}}};
            VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp[k], .framebuffer = fb, .renderArea = sc, .clearValueCount = 1, .pClearValues = &cv};
            vkCmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE); vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe); vkCmdDraw(cb, 3, 1, 0, 0); vkCmdEndRenderPass(cb);
        }
        VkBufferImageCopy cp = {.imageSubresource = {1, 0, 0, 1}, .imageExtent = {N, N, 1}}; vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &cp);
        VkImageMemoryBarrier ib = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, .image = si[idx], .subresourceRange = {1, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
        OK(vkEndCommandBuffer(cb));
        VkPipelineStageFlags ws = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo su = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &got, .pWaitDstStageMask = &ws, .commandBufferCount = 1, .pCommandBuffers = &cb}; OK(vkQueueSubmit(q, 1, &su, VK_NULL_HANDLE)); OK(vkQueueWaitIdle(q));
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1, .pSwapchains = &chain, .pImageIndices = &idx}; CHECK(vkQueuePresentKHR(q, &pi) >= 0);
        usleep(16000);
        hash = 1469598103934665603ull; for (int k = 0; k < N * N * 4; k++) hash = (hash ^ map[k]) * 1099511628211ull;
    }
    vkDestroyRenderPass(dev, rp[1], NULL);
    printf("%016llx\n", (unsigned long long)hash);
    fflush(stdout); _exit(0);
}
