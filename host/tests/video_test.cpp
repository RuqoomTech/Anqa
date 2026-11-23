// Headless video (#34, ADR 0008). Renders a test pattern the way a plugin would, through
// phal_api only, with a render pass and clear rectangles (no shaders in Phase 1), reads it
// back and checks every pixel; on lavapipe it also compares the frame hash with
// tools/golden/offscreen_pattern.txt.
// Exits 77 (skipped) when there is no Vulkan loader or device, unless ANQA_REQUIRE_VULKAN=1
// (CI), which also requires lavapipe and the validation layer.
#include "anqa_host.h"
#include "check.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr int kSkipped = 77;
constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;

// Eight colour bars over the top 160 rows. Only 0 and 1, which every GPU turns into the same
// 8-bit values. Below them, black with a white marker that moves 32 px per frame.
struct Rgb {
    float r, g, b;
};
constexpr Rgb kBars[8] = {{1, 1, 1}, {1, 1, 0}, {0, 1, 1}, {0, 1, 0},
                          {1, 0, 1}, {1, 0, 0}, {0, 0, 1}, {0, 0, 0}};
constexpr uint32_t kBarWidth = kWidth / 8;
constexpr uint32_t kBarsHeight = 160;
constexpr uint32_t kMarkerWidth = 16;
uint32_t marker_x(uint64_t index) { return 16 + 32 * static_cast<uint32_t>(index); }

Rgb expected(uint32_t x, uint32_t y, uint64_t index) {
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

bool load(const phal_vulkan& pv, Vk& vk) {
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        pv.get_instance_proc_addr(pv.instance, "vkGetDeviceProcAddr"));
    if (!gdpa) return false;
#define LOAD(name)                                                                 \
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
VkRenderPass make_render_pass(const Vk& vk, VkDevice dev) {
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
    VkSubpassDependency out{};
    out.srcSubpass = 0;
    out.dstSubpass = VK_SUBPASS_EXTERNAL;
    out.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    out.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    out.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    out.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = 1;
    info.pAttachments = &color;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 1;
    info.pDependencies = &out;
    VkRenderPass rp = VK_NULL_HANDLE;
    CHECK_EQ(vk.CreateRenderPass(dev, &info, nullptr, &rp), VK_SUCCESS);
    return rp;
}

void clear_rect(const Vk& vk, VkCommandBuffer cmd, Rgb c, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    VkClearAttachment att{};
    att.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    att.colorAttachment = 0;
    att.clearValue.color = {{c.r, c.g, c.b, 1.0f}};
    VkClearRect rect{};
    rect.rect = {{static_cast<int32_t>(x), static_cast<int32_t>(y)}, {w, h}};
    rect.layerCount = 1;
    vk.CmdClearAttachments(cmd, 1, &att, 1, &rect);
}

// Records the pattern into the begun frame and ends it; returns video_end_frame's result.
int draw(const phal_api* api, const Vk& vk, VkDevice dev, VkRenderPass rp, VkCommandBuffer cmd,
         const phal_frame& frame) {
    VkFramebufferCreateInfo fbi{};
    fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbi.renderPass = rp;
    fbi.attachmentCount = 1;
    fbi.pAttachments = &frame.view;
    fbi.width = frame.width;
    fbi.height = frame.height;
    fbi.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    CHECK_EQ(vk.CreateFramebuffer(dev, &fbi, nullptr, &fb), VK_SUCCESS);

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CHECK_EQ(vk.BeginCommandBuffer(cmd, &begin), VK_SUCCESS);
    VkClearValue black{};
    black.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    VkRenderPassBeginInfo rpb{};
    rpb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpb.renderPass = rp;
    rpb.framebuffer = fb;
    rpb.renderArea = {{0, 0}, {frame.width, frame.height}};
    rpb.clearValueCount = 1;
    rpb.pClearValues = &black;
    vk.CmdBeginRenderPass(cmd, &rpb, VK_SUBPASS_CONTENTS_INLINE);
    for (uint32_t i = 0; i < 8; ++i) clear_rect(vk, cmd, kBars[i], i * kBarWidth, 0, kBarWidth, kBarsHeight);
    clear_rect(vk, cmd, {1, 1, 1}, marker_x(frame.index), kBarsHeight, kMarkerWidth, kHeight - kBarsHeight);
    vk.CmdEndRenderPass(cmd);
    CHECK_EQ(vk.EndCommandBuffer(cmd), VK_SUCCESS);

    const int r = api->video_end_frame(&cmd, 1);
    vk.DestroyFramebuffer(dev, fb, nullptr);  // end_frame waited for the GPU
    return r;
}

// Every pixel against the pattern; prints the first few that differ.
void check_pixels(const std::vector<unsigned char>& rgba, uint64_t index) {
    int bad = 0;
    for (uint32_t y = 0; y < kHeight; ++y) {
        for (uint32_t x = 0; x < kWidth; ++x) {
            const Rgb e = expected(x, y, index);
            const unsigned char want[4] = {static_cast<unsigned char>(e.r * 255), static_cast<unsigned char>(e.g * 255),
                                           static_cast<unsigned char>(e.b * 255), 255};
            const unsigned char* got = &rgba[(std::size_t{y} * kWidth + x) * 4];
            if (std::memcmp(got, want, 4) != 0 && bad++ < 5) {
                std::fprintf(stderr, "frame %" PRIu64 " pixel (%u, %u): %u %u %u %u, want %u %u %u %u\n", index,
                             x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
            }
        }
    }
    CHECK_EQ(bad, 0);
}

uint64_t fnv1a64(const std::vector<unsigned char>& bytes) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (unsigned char b : bytes) {
        h ^= b;
        h *= 0x100000001b3ull;
    }
    return h;
}

// The first line of the golden file that isn't empty or a # comment, as hex; 0 if none.
uint64_t golden(const char* path) {
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        return std::strtoull(line.c_str(), nullptr, 16);
    }
    return 0;
}

void print_driver(const anqa_video_info& info) {
    const uint32_t d = info.driver_version;
    const uint32_t a = info.api_version;
    std::printf("driver: %s, version %u.%u.%u (0x%08x), Vulkan %u.%u.%u, validation %s\n", info.device_name,
                d >> 22, (d >> 12) & 0x3ff, d & 0xfff, d, a >> 22, (a >> 12) & 0x3ff, a & 0xfff,
                info.validation ? "on" : "off");
}

}  // namespace

int main() {
    const phal_api* api = anqa_host_api();
    const char* require_env = std::getenv("ANQA_REQUIRE_VULKAN");
    const bool require = require_env && std::strcmp(require_env, "1") == 0;
    std::vector<unsigned char> pixels(std::size_t{kWidth} * kHeight * 4);

    // Before video starts, every call refuses with STATE.
    CHECK(api->video_vulkan() == nullptr);
    CHECK_EQ(api->video_configure(kWidth, kHeight), PHAL_ERR_STATE);
    phal_frame frame;
    std::memset(&frame, 0xAB, sizeof frame);
    frame.size = sizeof frame;
    CHECK_EQ(api->video_begin_frame(&frame), PHAL_ERR_STATE);
    CHECK_EQ(frame.width, 0u);
    CHECK(frame.image == VK_NULL_HANDLE);
    CHECK_EQ(api->video_end_frame(nullptr, 0), PHAL_ERR_STATE);
    CHECK_EQ(api->video_queue_submit(nullptr, 0, VK_NULL_HANDLE), PHAL_ERR_STATE);
    anqa_video_info info{};
    CHECK_EQ(anqa_host_video_info(&info), PHAL_ERR_STATE);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), pixels.size()), PHAL_ERR_STATE);
    anqa_host_video_stop();  // not started: does nothing

    const int started = anqa_host_video_start_headless();
    if (started == PHAL_ERR_UNSUPPORTED && !require) {
        std::printf("skipped: no Vulkan loader or Vulkan 1.1 device\n");
        return check_failures() ? check_result() : kSkipped;
    }
    CHECK_EQ(started, PHAL_OK);
    if (started != PHAL_OK) return check_result();
    CHECK_EQ(anqa_host_video_start_headless(), PHAL_ERR_STATE);
    CHECK_EQ(anqa_host_video_info(nullptr), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_video_info(&info), PHAL_OK);
    print_driver(info);
    const bool lavapipe = std::strncmp(info.device_name, "llvmpipe", 8) == 0;
    if (require) {
        CHECK(lavapipe);
        CHECK_EQ(info.validation, 1u);
    }

    const phal_vulkan* pv = api->video_vulkan();
    CHECK(pv != nullptr);
    Vk vk{};
    const bool loaded = pv && load(*pv, vk);
    CHECK(loaded);
    if (!loaded) {
        anqa_host_video_stop();
        return check_result();
    }
    CHECK_EQ(pv->size, sizeof(phal_vulkan));
    CHECK(pv->api_version >= VK_API_VERSION_1_1);
    CHECK(pv->instance != VK_NULL_HANDLE);
    CHECK(pv->physical_device != VK_NULL_HANDLE);
    const VkDevice dev = pv->device;
    const VkRenderPass rp = make_render_pass(vk, dev);
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = pv->queue_family;
    VkCommandPool pool = VK_NULL_HANDLE;
    CHECK_EQ(vk.CreateCommandPool(dev, &pci, nullptr, &pool), VK_SUCCESS);
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.commandPool = pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    CHECK_EQ(vk.AllocateCommandBuffers(dev, &cai, &cmd), VK_SUCCESS);

    // Refusals before a frame image exists or while none is begun.
    CHECK_EQ(api->video_begin_frame(&frame), PHAL_ERR_STATE);  // not configured
    CHECK_EQ(api->video_begin_frame(nullptr), PHAL_ERR_INVALID);
    CHECK_EQ(api->video_configure(0, kHeight), PHAL_ERR_INVALID);
    CHECK_EQ(api->video_configure(kWidth, 1u << 30), PHAL_ERR_INVALID);
    CHECK_EQ(api->video_configure(kWidth, kHeight), PHAL_OK);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), pixels.size()), PHAL_ERR_STATE);  // no frame yet
    CHECK_EQ(api->video_end_frame(&cmd, 1), PHAL_ERR_STATE);  // no frame begun
    // Other queue work; an empty submission is valid Vulkan.
    CHECK_EQ(api->video_queue_submit(nullptr, 0, VK_NULL_HANDLE), PHAL_OK);
    CHECK_EQ(api->video_queue_submit(nullptr, 1, VK_NULL_HANDLE), PHAL_ERR_INVALID);

    // Frame 0, with the refusals that only apply inside a frame.
    std::memset(&frame, 0, sizeof frame);
    frame.size = sizeof frame;
    CHECK_EQ(api->video_begin_frame(&frame), PHAL_OK);
    CHECK_EQ(frame.size, sizeof frame);
    CHECK_EQ(frame.width, kWidth);
    CHECK_EQ(frame.height, kHeight);
    CHECK_EQ(frame.format, VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(frame.image != VK_NULL_HANDLE);
    CHECK(frame.view != VK_NULL_HANDLE);
    CHECK_EQ(frame.index, 0u);
    phal_frame again{};
    again.size = sizeof again;
    CHECK_EQ(api->video_begin_frame(&again), PHAL_ERR_STATE);
    CHECK_EQ(api->video_configure(kWidth, kHeight), PHAL_ERR_STATE);
    CHECK_EQ(api->video_end_frame(nullptr, 1), PHAL_ERR_INVALID);
    CHECK_EQ(api->video_end_frame(&cmd, 0), PHAL_ERR_INVALID);
    CHECK_EQ(draw(api, vk, dev, rp, cmd, frame), PHAL_OK);

    CHECK_EQ(anqa_host_video_read_frame(nullptr, pixels.size()), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), pixels.size() - 1), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), pixels.size()), PHAL_OK);
    check_pixels(pixels, 0);
    const uint64_t hash = fnv1a64(pixels);
    std::printf("frame 0 hash (FNV-1a 64): %016" PRIx64 "\n", hash);
    if (lavapipe) {
        const uint64_t want = golden(ANQA_GOLDEN_DIR "/offscreen_pattern.txt");
        if (hash != want) {
            std::fprintf(stderr, "frame 0 hash %016" PRIx64 ", golden %016" PRIx64 "\n", hash, want);
            print_driver(info);
        }
        CHECK_EQ(hash, want);
    } else {
        std::printf("not lavapipe: golden hash not compared (ADR 0008)\n");
    }

    // Frame 1: the index counts up and the marker moved.
    frame = {};
    frame.size = sizeof frame;
    CHECK_EQ(api->video_begin_frame(&frame), PHAL_OK);
    CHECK_EQ(frame.index, 1u);
    CHECK_EQ(draw(api, vk, dev, rp, cmd, frame), PHAL_OK);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), pixels.size()), PHAL_OK);
    check_pixels(pixels, 1);

    // A new size drops the last frame.
    CHECK_EQ(api->video_configure(64, 32), PHAL_OK);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), 64 * 32 * 4), PHAL_ERR_STATE);

    vk.DestroyCommandPool(dev, pool, nullptr);
    vk.DestroyRenderPass(dev, rp, nullptr);
    anqa_host_video_stop();
    CHECK(api->video_vulkan() == nullptr);
    CHECK_EQ(api->video_configure(kWidth, kHeight), PHAL_ERR_STATE);

    // Starting again works, and shows any validation error from the first run's teardown.
    CHECK_EQ(anqa_host_video_start_headless(), PHAL_OK);
    CHECK_EQ(anqa_host_video_info(&info), PHAL_OK);
    CHECK_EQ(info.validation_errors, 0u);
    anqa_host_video_stop();
    return check_result();
}
