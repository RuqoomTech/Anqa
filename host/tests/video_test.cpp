// Headless video (#34, ADR 0008). Renders a test pattern the way a plugin would, through
// phal_api only, with a render pass and clear rectangles (no shaders in Phase 1), reads it
// back and checks every pixel; on lavapipe it also compares the frame hash with
// tools/golden/offscreen_pattern.txt.
// Exits 77 (skipped) when there is no Vulkan loader or device, unless ANQA_REQUIRE_VULKAN=1
// (CI), which also requires lavapipe and the validation layer.
#include "pattern.h"

int main() {
    const phal_api* api = anqa_host_api();
    const bool require = vulkan_required();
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
    const bool lavapipe = is_lavapipe(info);
    CHECK_EQ(anqa_host_pump(), PHAL_ERR_STATE);  // no window, no input
    CHECK_EQ(info.window_width, 0u);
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
