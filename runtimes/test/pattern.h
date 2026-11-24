// The colour-bar test pattern (#34, #35, #39): what the test plugin draws, and what the host
// video tests draw and check, through phal_api and the Vulkan objects it hands out, with a
// render pass and clear rectangles (no shaders in Phase 1). Only phal.h: no host code, no test
// code, so the plugin and the tests share it.
#pragma once

#include "phal.h"

#include <cstdint>

namespace test_pattern {

constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;

// Eight colour bars over the top 160 rows. Only 0 and 1, which every GPU turns into the same
// 8-bit values. Below them, black with a white marker that moves 32 px per frame and starts
// over every 9 frames, so it always stays inside the frame.
struct Rgb {
    float r, g, b;
};
constexpr Rgb kBars[8] = {{1, 1, 1}, {1, 1, 0}, {0, 1, 1}, {0, 1, 0},
                          {1, 0, 1}, {1, 0, 0}, {0, 0, 1}, {0, 0, 0}};
constexpr uint32_t kBarWidth = kWidth / 8;
constexpr uint32_t kBarsHeight = 160;
constexpr uint32_t kMarkerWidth = 16;
inline uint32_t marker_x(uint64_t index) { return 16 + 32 * static_cast<uint32_t>(index % 9); }  // at most 272 + 16

inline Rgb expected(uint32_t x, uint32_t y, uint64_t index) {
    if (y < kBarsHeight) return kBars[x / kBarWidth];
    const bool marker = x >= marker_x(index) && x < marker_x(index) + kMarkerWidth;
    return marker ? Rgb{1, 1, 1} : Rgb{0, 0, 0};
}

struct Vk {
    PFN_vkCreateRenderPass CreateRenderPass;
    PFN_vkDestroyRenderPass DestroyRenderPass;
    PFN_vkCreateFramebuffer CreateFramebuffer;
    PFN_vkDestroyFramebuffer DestroyFramebuffer;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkCmdBeginRenderPass CmdBeginRenderPass;
    PFN_vkCmdEndRenderPass CmdEndRenderPass;
    PFN_vkCmdClearAttachments CmdClearAttachments;
};

// What drawing needs: the device's functions, a render pass and one command buffer.
struct Renderer {
    Vk vk{};
    VkDevice dev = VK_NULL_HANDLE;
    VkRenderPass rp = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
};

inline bool load(const phal_vulkan& pv, Vk& vk) {
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        pv.get_instance_proc_addr(pv.instance, "vkGetDeviceProcAddr"));
    if (!gdpa) return false;
#define LOAD(name)                                                         \
    vk.name = reinterpret_cast<PFN_vk##name>(gdpa(pv.device, "vk" #name)); \
    if (!vk.name) return false;
    LOAD(CreateRenderPass) LOAD(DestroyRenderPass) LOAD(CreateFramebuffer) LOAD(DestroyFramebuffer)
    LOAD(CreateCommandPool) LOAD(DestroyCommandPool) LOAD(AllocateCommandBuffers)
    LOAD(BeginCommandBuffer) LOAD(EndCommandBuffer) LOAD(CmdBeginRenderPass) LOAD(CmdEndRenderPass)
    LOAD(CmdClearAttachments)
#undef LOAD
    return true;
}

// Leaves the image in TRANSFER_SRC_OPTIMAL with its writes available to transfers (phal.h).
inline VkResult make_render_pass(const Vk& vk, VkDevice dev, VkRenderPass* out) {
    VkAttachmentDescription color{};
    color.format = VK_FORMAT_R8G8B8A8_UNORM;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &ref;
    VkSubpassDependency dep{};
    dep.srcSubpass = 0;
    dep.dstSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = 1;
    info.pAttachments = &color;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 1;
    info.pDependencies = &dep;
    return vk.CreateRenderPass(dev, &info, nullptr, out);
}

inline void renderer_destroy(Renderer& r) {
    if (r.pool) r.vk.DestroyCommandPool(r.dev, r.pool, nullptr);  // frees r.cmd
    if (r.rp) r.vk.DestroyRenderPass(r.dev, r.rp, nullptr);
    r = Renderer{};
}

// Loads the functions and makes the render pass and command buffer. On failure everything
// made so far is destroyed again; returns PHAL_OK, PHAL_ERR_UNSUPPORTED (a function missing)
// or PHAL_ERR_NO_MEMORY.
inline int renderer_create(const phal_vulkan& pv, Renderer* out) {
    Renderer r;
    if (!load(pv, r.vk)) return PHAL_ERR_UNSUPPORTED;
    r.dev = pv.device;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = pv.queue_family;
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    if (make_render_pass(r.vk, r.dev, &r.rp) != VK_SUCCESS ||
        r.vk.CreateCommandPool(r.dev, &pci, nullptr, &r.pool) != VK_SUCCESS ||
        (cai.commandPool = r.pool, r.vk.AllocateCommandBuffers(r.dev, &cai, &r.cmd)) != VK_SUCCESS) {
        renderer_destroy(r);
        return PHAL_ERR_NO_MEMORY;
    }
    *out = r;
    return PHAL_OK;
}

inline void clear_rect(const Vk& vk, VkCommandBuffer cmd, Rgb c, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    VkClearAttachment att{};
    att.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    att.colorAttachment = 0;
    att.clearValue.color = {{c.r, c.g, c.b, 1.0f}};
    VkClearRect rect{};
    rect.rect = {{static_cast<int32_t>(x), static_cast<int32_t>(y)}, {w, h}};
    rect.layerCount = 1;
    vk.CmdClearAttachments(cmd, 1, &att, 1, &rect);
}

// Records the pattern into the begun frame (kWidth x kHeight) and ends it. Returns
// video_end_frame's result, or PHAL_ERR_NO_MEMORY if Vulkan fails before that; either way the
// frame is over only if end_frame ran.
inline int draw(const phal_api* api, const Renderer& r, const phal_frame& frame) {
    const Vk& vk = r.vk;
    VkFramebufferCreateInfo fbi{};
    fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbi.renderPass = r.rp;
    fbi.attachmentCount = 1;
    fbi.pAttachments = &frame.view;
    fbi.width = frame.width;
    fbi.height = frame.height;
    fbi.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    if (vk.CreateFramebuffer(r.dev, &fbi, nullptr, &fb) != VK_SUCCESS) return PHAL_ERR_NO_MEMORY;

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vk.BeginCommandBuffer(r.cmd, &begin) != VK_SUCCESS) {
        vk.DestroyFramebuffer(r.dev, fb, nullptr);
        return PHAL_ERR_NO_MEMORY;
    }
    VkClearValue black{};
    black.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    VkRenderPassBeginInfo rpb{};
    rpb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpb.renderPass = r.rp;
    rpb.framebuffer = fb;
    rpb.renderArea = {{0, 0}, {frame.width, frame.height}};
    rpb.clearValueCount = 1;
    rpb.pClearValues = &black;
    vk.CmdBeginRenderPass(r.cmd, &rpb, VK_SUBPASS_CONTENTS_INLINE);
    for (uint32_t i = 0; i < 8; ++i) clear_rect(vk, r.cmd, kBars[i], i * kBarWidth, 0, kBarWidth, kBarsHeight);
    clear_rect(vk, r.cmd, {1, 1, 1}, marker_x(frame.index), kBarsHeight, kMarkerWidth, kHeight - kBarsHeight);
    vk.CmdEndRenderPass(r.cmd);
    if (vk.EndCommandBuffer(r.cmd) != VK_SUCCESS) {
        vk.DestroyFramebuffer(r.dev, fb, nullptr);
        return PHAL_ERR_NO_MEMORY;
    }

    const int result = api->video_end_frame(&r.cmd, 1);
    vk.DestroyFramebuffer(r.dev, fb, nullptr);  // end_frame waited for the GPU
    return result;
}

}  // namespace test_pattern
