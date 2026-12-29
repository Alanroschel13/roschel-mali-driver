// What the game asks of the driver, counted and written to the log, and the driver's name. Nothing here changes what is drawn.
#include "roschel.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }

// ---- counters: since the last report line
enum { DRAW, DISPATCH, SUBMIT, PASS, PASS_LOAD, PASS_DEPTH_STORE, PASS_JOIN, PASS_SMALL, BARRIER, BARRIER_ALL, COPY, PIPE_GFX, PIPE_COMP, IMAGE, MEMORY, NCOUNT };
static const char *const count_name[NCOUNT] = {"draws", "dispatches", "submits", "passes", "loading", "depth-stored", "joinable", "small", "barriers", "all-stage",
                                               "copies", "gfx-pipelines", "comp-pipelines", "images", "allocations"};
static atomic_uint count[NCOUNT];
static atomic_uint pipe_us, pipe_worst_us;
#define ADD(c) atomic_fetch_add_explicit(&count[c], 1, memory_order_relaxed)

// ---- the stock function behind each watched one. A name keeps the first function it was asked for; another one (a second device whose driver answers
// differently) is handed out unwatched, so a call never reaches the wrong device
#define STOCK(fn) static _Atomic(PFN_##fn) s_##fn
#define CALL(fn) atomic_load_explicit(&s_##fn, memory_order_relaxed)

static VkResult failed(const char *what, VkResult r) {
    static atomic_int left = 200;
    if (r < 0 && atomic_fetch_sub(&left, 1) > 0) log_line("FAILED %s: %d%s", what, r, r == VK_ERROR_DEVICE_LOST ? " (the GPU was reset)" : "");
    return r;
}

// ---- the GPU, and this driver's name on it
static int is_bc(VkFormat f) { return f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_BC7_SRGB_BLOCK; }

static void rename_device(VkPhysicalDeviceProperties *p) {
    char n[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE]; snprintf(n, sizeof n, "%.200s (Roschel " ROSCHEL_VERSION ")", p->deviceName);
    memcpy(p->deviceName, n, sizeof n);
}
static void rename_driver(char *name, char *info) {   // the driver ID stays Arm's: emulators choose their Mali workarounds by it
    char i[VK_MAX_DRIVER_INFO_SIZE]; snprintf(i, sizeof i, ROSCHEL_VERSION " on %.180s", info);
    snprintf(name, VK_MAX_DRIVER_NAME_SIZE, "%s", ROSCHEL_NAME); memcpy(info, i, sizeof i);
}

STOCK(vkGetPhysicalDeviceProperties);
static VKAPI_ATTR void VKAPI_CALL w_vkGetPhysicalDeviceProperties(VkPhysicalDevice d, VkPhysicalDeviceProperties *p) {
    CALL(vkGetPhysicalDeviceProperties)(d, p); rename_device(p);
}
static void props2(VkPhysicalDeviceProperties2 *p) {
    rename_device(&p->properties);
    for (VkBaseOutStructure *s = p->pNext; s; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES) { VkPhysicalDeviceDriverProperties *q = (void *)s; rename_driver(q->driverName, q->driverInfo); }
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES) { VkPhysicalDeviceVulkan12Properties *q = (void *)s; rename_driver(q->driverName, q->driverInfo); }
    }
}
#define PROPS2(fn) STOCK(fn); static VKAPI_ATTR void VKAPI_CALL w_##fn(VkPhysicalDevice d, VkPhysicalDeviceProperties2 *p) { CALL(fn)(d, p); props2(p); }
PROPS2(vkGetPhysicalDeviceProperties2) PROPS2(vkGetPhysicalDeviceProperties2KHR)

// textures the GPU cannot read: each format said once
static void format_asked(VkFormat f, VkFormatFeatureFlags optimal) {
    static atomic_uint said;
    if (!is_bc(f) || optimal & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) return;
    unsigned bit = 1u << (f - VK_FORMAT_BC1_RGB_UNORM_BLOCK);
    if (!(atomic_fetch_or(&said, bit) & bit)) log_line("texture format %d (BC) asked for: this GPU cannot read it", f);
}
STOCK(vkGetPhysicalDeviceFormatProperties);
static VKAPI_ATTR void VKAPI_CALL w_vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice d, VkFormat f, VkFormatProperties *p) {
    CALL(vkGetPhysicalDeviceFormatProperties)(d, f, p); format_asked(f, p->optimalTilingFeatures);
}
#define FORMAT2(fn) STOCK(fn); static VKAPI_ATTR void VKAPI_CALL w_##fn(VkPhysicalDevice d, VkFormat f, VkFormatProperties2 *p) { \
    CALL(fn)(d, f, p); format_asked(f, p->formatProperties.optimalTilingFeatures); }
FORMAT2(vkGetPhysicalDeviceFormatProperties2) FORMAT2(vkGetPhysicalDeviceFormatProperties2KHR)

static void describe(VkPhysicalDevice d) {
    PFN_vkGetPhysicalDeviceProperties f = CALL(vkGetPhysicalDeviceProperties);
    if (!f) return;
    VkPhysicalDeviceProperties p; f(d, &p);
    log_line("GPU: %s, vendor %#x, device %#x, Vulkan %u.%u.%u, driver version %#x", p.deviceName, p.vendorID, p.deviceID, VK_API_VERSION_MAJOR(p.apiVersion),
             VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion), p.driverVersion);
    if (p.vendorID == 0x13b5) log_line("Arm Mali%s", strstr(p.deviceName, "G615") ? "-G615: the GPU this driver is tuned for" : ": not a G615, so untested here");
    else log_line("not an Arm GPU: this driver is made for Mali");
}

STOCK(vkCreateDevice);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateDevice(VkPhysicalDevice d, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    log_open();
    describe(d);
    for (uint32_t i = 0; i < ci->enabledExtensionCount;) {
        char b[1500] = ""; size_t n = 0;
        while (i < ci->enabledExtensionCount && n + strlen(ci->ppEnabledExtensionNames[i]) + 2 < sizeof b)
            n += (size_t)snprintf(b + n, sizeof b - n, " %s", ci->ppEnabledExtensionNames[i++]);
        log_line("device extensions:%s", b);
        if (!n) break;
    }
    return failed("vkCreateDevice", CALL(vkCreateDevice)(d, ci, a, out));
}

// ---- images and memory
STOCK(vkCreateImage);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateImage(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *out) {
    ADD(IMAGE);
    // a render target that is also a storage image or changes format may lose Arm's frame buffer compression: the first ones are listed
    static atomic_int left = 60;
    int target = (c->usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) != 0;
    if (target && (c->usage & VK_IMAGE_USAGE_STORAGE_BIT || c->flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) && atomic_fetch_sub(&left, 1) > 0)
        log_line("render target %ux%u format %d, %u layers, %d samples:%s%s", c->extent.width, c->extent.height, c->format, c->arrayLayers, c->samples,
                 c->usage & VK_IMAGE_USAGE_STORAGE_BIT ? " storage" : "", c->flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT ? " mutable" : "");
    VkResult r = CALL(vkCreateImage)(d, c, a, out);
    if (r < 0) { char w[128]; snprintf(w, sizeof w, "vkCreateImage %ux%u format %d usage %#x", c->extent.width, c->extent.height, c->format, c->usage); failed(w, r); }
    return r;
}
STOCK(vkAllocateMemory);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo *i, const VkAllocationCallbacks *a, VkDeviceMemory *m) {
    ADD(MEMORY);
    VkResult r = CALL(vkAllocateMemory)(d, i, a, m);
    if (r < 0) { char w[80]; snprintf(w, sizeof w, "vkAllocateMemory of %llu bytes", (unsigned long long)i->allocationSize); failed(w, r); }
    return r;
}

// ---- pipelines: how long the driver takes to compile them
static void compiled(double t0) {
    unsigned us = (unsigned)((now_ms() - t0) * 1e3), w = atomic_load(&pipe_worst_us);
    atomic_fetch_add(&pipe_us, us);
    while (us > w && !atomic_compare_exchange_weak(&pipe_worst_us, &w, us)) {}
}
STOCK(vkCreateGraphicsPipelines);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateGraphicsPipelines(VkDevice d, VkPipelineCache c, uint32_t n, const VkGraphicsPipelineCreateInfo *i, const VkAllocationCallbacks *a, VkPipeline *p) {
    double t = now_ms(); VkResult r = CALL(vkCreateGraphicsPipelines)(d, c, n, i, a, p);
    atomic_fetch_add(&count[PIPE_GFX], n); compiled(t); return failed("vkCreateGraphicsPipelines", r);
}
STOCK(vkCreateComputePipelines);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateComputePipelines(VkDevice d, VkPipelineCache c, uint32_t n, const VkComputePipelineCreateInfo *i, const VkAllocationCallbacks *a, VkPipeline *p) {
    double t = now_ms(); VkResult r = CALL(vkCreateComputePipelines)(d, c, n, i, a, p);
    atomic_fetch_add(&count[PIPE_COMP], n); compiled(t); return failed("vkCreateComputePipelines", r);
}

// ---- render passes. Mali keeps a tile's pixels in the GPU while a pass runs; each pass has a fixed cost, and reading the old picture back (load) or writing
// depth out (store) costs memory traffic
enum { RP_LOAD = 1, RP_DEPTH_STORE = 2 };
typedef struct rp { VkRenderPass h; unsigned what; struct rp *next; } rp;
static rp *rps[1024]; static pthread_mutex_t rps_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned rp_slot(VkRenderPass h) { uint64_t k = (uint64_t)h; return (unsigned)((k * 0x9E3779B97F4A7C15ull) >> 54); }
static void rp_add(VkRenderPass h, unsigned what) {
    rp *r = malloc(sizeof *r); if (!r) return;
    unsigned s = rp_slot(h); r->h = h; r->what = what;
    pthread_mutex_lock(&rps_mu); r->next = rps[s]; rps[s] = r; pthread_mutex_unlock(&rps_mu);
}
static unsigned rp_get(VkRenderPass h) {
    unsigned w = 0; pthread_mutex_lock(&rps_mu);
    for (rp *r = rps[rp_slot(h)]; r; r = r->next) if (r->h == h) { w = r->what; break; }
    pthread_mutex_unlock(&rps_mu); return w;
}
static void rp_del(VkRenderPass h) {
    pthread_mutex_lock(&rps_mu);
    for (rp **q = &rps[rp_slot(h)]; *q; q = &(*q)->next) if ((*q)->h == h) { rp *r = *q; *q = r->next; free(r); break; }
    pthread_mutex_unlock(&rps_mu);
}
static int has_depth(VkFormat f) { return f >= VK_FORMAT_D16_UNORM && f <= VK_FORMAT_D32_SFLOAT_S8_UINT; }
#define RP_WHAT(ci, w) for (uint32_t k = 0; k < (ci)->attachmentCount; k++) { \
    if ((ci)->pAttachments[k].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) w |= RP_LOAD; \
    if (has_depth((ci)->pAttachments[k].format) && (ci)->pAttachments[k].storeOp == VK_ATTACHMENT_STORE_OP_STORE) w |= RP_DEPTH_STORE; }
#define CREATE_RP(fn, T) STOCK(fn); static VKAPI_ATTR VkResult VKAPI_CALL w_##fn(VkDevice d, const T *i, const VkAllocationCallbacks *a, VkRenderPass *p) { \
    VkResult r = CALL(fn)(d, i, a, p); if (r >= 0) { unsigned w = 0; RP_WHAT(i, w) rp_add(*p, w); } return failed(#fn, r); }
CREATE_RP(vkCreateRenderPass, VkRenderPassCreateInfo) CREATE_RP(vkCreateRenderPass2, VkRenderPassCreateInfo2) CREATE_RP(vkCreateRenderPass2KHR, VkRenderPassCreateInfo2)
STOCK(vkDestroyRenderPass);
static VKAPI_ATTR void VKAPI_CALL w_vkDestroyRenderPass(VkDevice d, VkRenderPass p, const VkAllocationCallbacks *a) { if (p) rp_del(p); CALL(vkDestroyRenderPass)(d, p, a); }

// joinable: the pass draws on the same target as the one before it in the same command buffer and loads what that one left
static void pass(VkCommandBuffer c, uint64_t target, unsigned what, VkRect2D area) {
    static _Thread_local VkCommandBuffer last_c; static _Thread_local uint64_t last_t;
    ADD(PASS);
    if (what & RP_LOAD) ADD(PASS_LOAD);
    if (what & RP_DEPTH_STORE) ADD(PASS_DEPTH_STORE);
    if (what & RP_LOAD && target && c == last_c && target == last_t) ADD(PASS_JOIN);
    if ((uint64_t)area.extent.width * area.extent.height <= 128 * 128) ADD(PASS_SMALL);
    last_c = c; last_t = target;
}
STOCK(vkCmdBeginRenderPass);
static VKAPI_ATTR void VKAPI_CALL w_vkCmdBeginRenderPass(VkCommandBuffer c, const VkRenderPassBeginInfo *b, VkSubpassContents s) {
    pass(c, (uint64_t)b->framebuffer, rp_get(b->renderPass), b->renderArea); CALL(vkCmdBeginRenderPass)(c, b, s);
}
#define BEGIN_RP2(fn) STOCK(fn); static VKAPI_ATTR void VKAPI_CALL w_##fn(VkCommandBuffer c, const VkRenderPassBeginInfo *b, const VkSubpassBeginInfo *s) { \
    pass(c, (uint64_t)b->framebuffer, rp_get(b->renderPass), b->renderArea); CALL(fn)(c, b, s); }
BEGIN_RP2(vkCmdBeginRenderPass2) BEGIN_RP2(vkCmdBeginRenderPass2KHR)
static void rendering(VkCommandBuffer c, const VkRenderingInfo *i) {
    unsigned w = 0; uint64_t t = 0;
    for (uint32_t k = 0; k < i->colorAttachmentCount; k++) {
        const VkRenderingAttachmentInfo *a = &i->pColorAttachments[k]; if (!a->imageView) continue;
        if (!t) t = (uint64_t)a->imageView;
        if (a->loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) w |= RP_LOAD;
    }
    const VkRenderingAttachmentInfo *z = i->pDepthAttachment;
    if (z && z->imageView) {
        if (!t) t = (uint64_t)z->imageView;
        if (z->loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) w |= RP_LOAD;
        if (z->storeOp == VK_ATTACHMENT_STORE_OP_STORE) w |= RP_DEPTH_STORE;
    }
    if (!(i->flags & VK_RENDERING_RESUMING_BIT)) pass(c, t, w, i->renderArea);
}
#define RENDERING(fn) STOCK(fn); static VKAPI_ATTR void VKAPI_CALL w_##fn(VkCommandBuffer c, const VkRenderingInfo *i) { rendering(c, i); CALL(fn)(c, i); }
RENDERING(vkCmdBeginRendering) RENDERING(vkCmdBeginRenderingKHR)

// ---- draws, dispatches, copies, barriers
#define COUNTED(fn, what, params, args) STOCK(fn); static VKAPI_ATTR void VKAPI_CALL w_##fn params { ADD(what); CALL(fn) args; }
COUNTED(vkCmdDraw, DRAW, (VkCommandBuffer c, uint32_t v, uint32_t i, uint32_t fv, uint32_t fi), (c, v, i, fv, fi))
COUNTED(vkCmdDrawIndexed, DRAW, (VkCommandBuffer c, uint32_t n, uint32_t i, uint32_t f, int32_t o, uint32_t fi), (c, n, i, f, o, fi))
COUNTED(vkCmdDrawIndirect, DRAW, (VkCommandBuffer c, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t s), (c, b, o, n, s))
COUNTED(vkCmdDrawIndexedIndirect, DRAW, (VkCommandBuffer c, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t s), (c, b, o, n, s))
COUNTED(vkCmdDispatch, DISPATCH, (VkCommandBuffer c, uint32_t x, uint32_t y, uint32_t z), (c, x, y, z))
COUNTED(vkCmdDispatchIndirect, DISPATCH, (VkCommandBuffer c, VkBuffer b, VkDeviceSize o), (c, b, o))
COUNTED(vkCmdCopyBuffer, COPY, (VkCommandBuffer c, VkBuffer s, VkBuffer d, uint32_t n, const VkBufferCopy *r), (c, s, d, n, r))
COUNTED(vkCmdCopyImage, COPY, (VkCommandBuffer c, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageCopy *r), (c, s, sl, d, dl, n, r))
COUNTED(vkCmdCopyBufferToImage, COPY, (VkCommandBuffer c, VkBuffer s, VkImage d, VkImageLayout l, uint32_t n, const VkBufferImageCopy *r), (c, s, d, l, n, r))
COUNTED(vkCmdCopyImageToBuffer, COPY, (VkCommandBuffer c, VkImage s, VkImageLayout l, VkBuffer d, uint32_t n, const VkBufferImageCopy *r), (c, s, l, d, n, r))
COUNTED(vkCmdBlitImage, COPY, (VkCommandBuffer c, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageBlit *r, VkFilter f), (c, s, sl, d, dl, n, r, f))

STOCK(vkCmdPipelineBarrier);
static VKAPI_ATTR void VKAPI_CALL w_vkCmdPipelineBarrier(VkCommandBuffer c, VkPipelineStageFlags s, VkPipelineStageFlags d, VkDependencyFlags f, uint32_t nm, const VkMemoryBarrier *m,
                                                        uint32_t nb, const VkBufferMemoryBarrier *b, uint32_t ni, const VkImageMemoryBarrier *i) {
    ADD(BARRIER);
    if ((s | d) & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) ADD(BARRIER_ALL);
    CALL(vkCmdPipelineBarrier)(c, s, d, f, nm, m, nb, b, ni, i);
}
static void barrier2(const VkDependencyInfo *i) {
    VkPipelineStageFlags2 s = 0; ADD(BARRIER);
    for (uint32_t k = 0; k < i->memoryBarrierCount; k++) s |= i->pMemoryBarriers[k].srcStageMask | i->pMemoryBarriers[k].dstStageMask;
    for (uint32_t k = 0; k < i->bufferMemoryBarrierCount; k++) s |= i->pBufferMemoryBarriers[k].srcStageMask | i->pBufferMemoryBarriers[k].dstStageMask;
    for (uint32_t k = 0; k < i->imageMemoryBarrierCount; k++) s |= i->pImageMemoryBarriers[k].srcStageMask | i->pImageMemoryBarriers[k].dstStageMask;
    if (s & VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT) ADD(BARRIER_ALL);
}
#define BARRIER2(fn) STOCK(fn); static VKAPI_ATTR void VKAPI_CALL w_##fn(VkCommandBuffer c, const VkDependencyInfo *i) { barrier2(i); CALL(fn)(c, i); }
BARRIER2(vkCmdPipelineBarrier2) BARRIER2(vkCmdPipelineBarrier2KHR)

// ---- submits and frames
STOCK(vkQueueSubmit);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) { ADD(SUBMIT); return failed("vkQueueSubmit", CALL(vkQueueSubmit)(q, n, s, f)); }
#define SUBMIT2(fn) STOCK(fn); static VKAPI_ATTR VkResult VKAPI_CALL w_##fn(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f) { ADD(SUBMIT); return failed(#fn, CALL(fn)(q, n, s, f)); }
SUBMIT2(vkQueueSubmit2) SUBMIT2(vkQueueSubmit2KHR)

#define REPORT_MS 5000.0
static void frame(void) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static double start, last, worst; static unsigned frames, slow, first = 1;
    double t = now_ms();
    pthread_mutex_lock(&mu);
    if (!first) { double d = t - last; frames++; if (d > worst) worst = d; if (d > 33.4) slow++; }
    else { start = t; first = 0; log_line("first frame"); }
    last = t;
    if (t - start >= REPORT_MS && frames) {
        double per = 1.0 / frames; char b[900]; size_t n = 0;
        for (int i = 0; i < NCOUNT; i++) {
            unsigned v = atomic_exchange(&count[i], 0);
            if (!v) continue;
            if (i < PIPE_GFX) n += (size_t)snprintf(b + n, sizeof b - n, " %s %.1f", count_name[i], v * per);
            else n += (size_t)snprintf(b + n, sizeof b - n, "%s %s %u", i == PIPE_GFX || !strstr(b, "| new:") ? " | new:" : "", count_name[i], v);
        }
        log_line("%.1f fps, worst frame %.1f ms, %u over 33 ms | a frame:%s | compiling %.1f ms, longest %.1f ms", frames * 1e3 / (t - start), worst, slow, b,
                 atomic_exchange(&pipe_us, 0) / 1e3, atomic_exchange(&pipe_worst_us, 0) / 1e3);
        start = t; frames = slow = 0; worst = 0;
    }
    pthread_mutex_unlock(&mu);
}
STOCK(vkQueuePresentKHR);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkQueuePresentKHR(VkQueue q, const VkPresentInfoKHR *p) { frame(); return CALL(vkQueuePresentKHR)(q, p); }
// Android's loader does the present itself and asks the driver only for this
typedef VkResult (VKAPI_PTR *PFN_vkQueueSignalReleaseImageANDROID)(VkQueue, uint32_t, const VkSemaphore *, VkImage, int *);
STOCK(vkQueueSignalReleaseImageANDROID);
static VKAPI_ATTR VkResult VKAPI_CALL w_vkQueueSignalReleaseImageANDROID(VkQueue q, uint32_t n, const VkSemaphore *s, VkImage i, int *fd) {
    frame(); return failed("vkQueueSignalReleaseImageANDROID", CALL(vkQueueSignalReleaseImageANDROID)(q, n, s, i, fd));
}

STOCK(vkGetDeviceProcAddr);
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_vkGetDeviceProcAddr(VkDevice d, const char *name) {
    PFN_vkVoidFunction f = CALL(vkGetDeviceProcAddr)(d, name);
    return f ? watch(name, f) : NULL;
}

// ---- the names
typedef struct { const char *name; PFN_vkVoidFunction mine; _Atomic(PFN_vkVoidFunction) *stock; } entry;
#define E(fn) {#fn, (PFN_vkVoidFunction)w_##fn, (_Atomic(PFN_vkVoidFunction) *)(void *)&s_##fn}
static const entry table[] = {
    E(vkGetDeviceProcAddr), E(vkCreateDevice), E(vkGetPhysicalDeviceProperties), E(vkGetPhysicalDeviceProperties2), E(vkGetPhysicalDeviceProperties2KHR),
    E(vkGetPhysicalDeviceFormatProperties), E(vkGetPhysicalDeviceFormatProperties2), E(vkGetPhysicalDeviceFormatProperties2KHR),
    E(vkCreateImage), E(vkAllocateMemory), E(vkCreateGraphicsPipelines), E(vkCreateComputePipelines),
    E(vkCreateRenderPass), E(vkCreateRenderPass2), E(vkCreateRenderPass2KHR), E(vkDestroyRenderPass),
    E(vkCmdBeginRenderPass), E(vkCmdBeginRenderPass2), E(vkCmdBeginRenderPass2KHR), E(vkCmdBeginRendering), E(vkCmdBeginRenderingKHR),
    E(vkCmdDraw), E(vkCmdDrawIndexed), E(vkCmdDrawIndirect), E(vkCmdDrawIndexedIndirect), E(vkCmdDispatch), E(vkCmdDispatchIndirect),
    E(vkCmdCopyBuffer), E(vkCmdCopyImage), E(vkCmdCopyBufferToImage), E(vkCmdCopyImageToBuffer), E(vkCmdBlitImage),
    E(vkCmdPipelineBarrier), E(vkCmdPipelineBarrier2), E(vkCmdPipelineBarrier2KHR),
    E(vkQueueSubmit), E(vkQueueSubmit2), E(vkQueueSubmit2KHR), E(vkQueuePresentKHR), E(vkQueueSignalReleaseImageANDROID),
};
PFN_vkVoidFunction watch(const char *name, PFN_vkVoidFunction f) {
    for (unsigned i = 0; i < sizeof table / sizeof *table; i++) {
        if (strcmp(table[i].name, name)) continue;
        PFN_vkVoidFunction had = NULL;
        if (atomic_compare_exchange_strong(table[i].stock, &had, f) || had == f) return table[i].mine;
        return f;
    }
    return f;
}
