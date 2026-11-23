// SDL window and swapchain (#35). Draws the test pattern into a window and presents it,
// resizes the window several times and minimises it, then checks that validation saw no
// error, leaks from rebuilt swapchains at teardown included. Rendering goes through phal_api
// only; the test moves the window itself with SDL, as a user would.
// CTest runs it on SDL's offscreen driver (no display needed: VK_EXT_headless_surface) on
// lavapipe. `host_window_test --visible` uses the real display for about five seconds instead.
// Exits 77 (skipped) without SDL video or Vulkan, unless ANQA_REQUIRE_VULKAN=1.
#include "pattern.h"

#include <SDL3/SDL.h>

namespace {

struct Renderer {
    const phal_api* api;
    Vk vk;
    VkDevice dev;
    VkRenderPass rp;
    VkCommandBuffer cmd;
};

// One frame of the pattern, begun and ended.
bool render(const Renderer& r) {
    phal_frame frame{};
    frame.size = sizeof frame;
    if (r.api->video_begin_frame(&frame) != PHAL_OK) return false;
    return draw(r.api, r.vk, r.dev, r.rp, r.cmd, frame) == PHAL_OK;
}

anqa_video_info info_now() {
    anqa_video_info info{};
    CHECK_EQ(anqa_host_video_info(&info), PHAL_OK);
    return info;
}

// The host's window: the only one this process opens.
SDL_Window* host_window() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    SDL_Window* w = windows && count == 1 ? windows[0] : nullptr;
    SDL_free(windows);
    return w;
}

}  // namespace

int main(int argc, char** argv) {
    const bool visible = argc > 1 && std::strcmp(argv[1], "--visible") == 0;
    const bool require = vulkan_required();
    const phal_api* api = anqa_host_api();

    CHECK_EQ(anqa_host_video_start_window(nullptr, 640, 480), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_video_start_window("Anqa", 0, 480), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_video_pump(), PHAL_ERR_STATE);  // not started
    const int started = anqa_host_video_start_window("Anqa window test", 640, 480);
    if (started == PHAL_ERR_UNSUPPORTED && !require) {
        std::printf("skipped: no SDL video, Vulkan loader or device that can present\n");
        return check_failures() ? check_result() : kSkipped;
    }
    CHECK_EQ(started, PHAL_OK);
    if (started != PHAL_OK) return check_result();
    CHECK_EQ(anqa_host_video_start_headless(), PHAL_ERR_STATE);
    CHECK_EQ(anqa_host_video_start_window("again", 640, 480), PHAL_ERR_STATE);
    anqa_video_info info = info_now();
    print_driver(info);
    const bool lavapipe = is_lavapipe(info);
    if (require) {
        CHECK(lavapipe);
        CHECK_EQ(info.validation, 1u);
    }
    SDL_Window* window = host_window();
    CHECK(window != nullptr);

    const phal_vulkan* pv = api->video_vulkan();
    Renderer r{api, {}, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    const bool loaded = pv && window && load(*pv, r.vk);
    CHECK(loaded);
    if (!loaded) {
        anqa_host_video_stop();
        return check_result();
    }
    r.dev = pv->device;
    r.rp = make_render_pass(r.vk, r.dev);
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = pv->queue_family;
    VkCommandPool pool = VK_NULL_HANDLE;
    CHECK_EQ(r.vk.CreateCommandPool(r.dev, &pci, nullptr, &pool), VK_SUCCESS);
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.commandPool = pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    CHECK_EQ(r.vk.AllocateCommandBuffers(r.dev, &cai, &r.cmd), VK_SUCCESS);
    CHECK_EQ(api->video_configure(kWidth, kHeight), PHAL_OK);

    // Frames present, and the frame itself is what the headless test sees.
    CHECK_EQ(anqa_host_video_pump(), 0);
    CHECK(render(r));
    std::vector<unsigned char> pixels(std::size_t{kWidth} * kHeight * 4);
    CHECK_EQ(anqa_host_video_read_frame(pixels.data(), pixels.size()), PHAL_OK);
    check_pixels(pixels, 0);
    if (lavapipe) CHECK_EQ(fnv1a64(pixels), golden(ANQA_GOLDEN_DIR "/offscreen_pattern.txt"));
    for (int i = 0; i < 2; ++i) CHECK(render(r));
    info = info_now();
    CHECK_EQ(info.presents, 3u);
    CHECK(info.window_width > 0 && info.window_height > 0);
    std::printf("window %ux%u\n", info.window_width, info.window_height);

    // Each resize gives a swapchain of the window's new pixel size at the next frame, in both
    // directions and both aspect ratios (the blit letterboxes or pillarboxes the frame).
    const int sizes[][2] = {{800, 600}, {320, 200}, {1024, 300}, {300, 1024}, {640, 480}};
    for (const auto& size : sizes) {
        CHECK(SDL_SetWindowSize(window, size[0], size[1]));
        SDL_SyncWindow(window);
        CHECK_EQ(anqa_host_video_pump(), 0);
        const uint64_t before = info_now().presents;
        CHECK(render(r));
        CHECK(render(r));
        info = info_now();
        CHECK_EQ(info.presents, before + 2);
        int w = 0;
        int h = 0;
        CHECK(SDL_GetWindowSizeInPixels(window, &w, &h));
        if (!visible) {  // a real window manager may adjust the size it was asked for
            CHECK_EQ(info.window_width, static_cast<uint32_t>(w));
            CHECK_EQ(info.window_height, static_cast<uint32_t>(h));
        }
        std::printf("resized to %dx%d: swapchain %ux%u\n", w, h, info.window_width, info.window_height);
    }

    // Minimised: frames still render, nothing is shown, and restoring shows them again. SDL's
    // offscreen driver can't minimise, so there the window is hidden, which the host treats the
    // same way (no swapchain).
    const bool minimised = SDL_MinimizeWindow(window) && (SDL_SyncWindow(window), true) &&
                           (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
    if (!minimised) {
        std::printf("SDL's %s driver can't minimise: hiding the window instead\n", SDL_GetCurrentVideoDriver());
        CHECK(SDL_HideWindow(window));
        SDL_SyncWindow(window);
    }
    CHECK_EQ(anqa_host_video_pump(), 0);
    const uint64_t before = info_now().presents;
    CHECK(render(r));
    CHECK(render(r));
    info = info_now();
    CHECK_EQ(info.presents, before);
    CHECK_EQ(info.window_width, 0u);
    CHECK(minimised ? SDL_RestoreWindow(window) : SDL_ShowWindow(window));
    SDL_SyncWindow(window);
    CHECK_EQ(anqa_host_video_pump(), 0);
    CHECK(render(r));
    info = info_now();
    CHECK_EQ(info.presents, before + 1);
    CHECK(info.window_width > 0);

    // --visible: about five seconds at 60 Hz, a new size every second; closing ends it early.
    for (int i = 0; visible && i < 300; ++i) {
        if (anqa_host_video_pump() == 1) break;
        if (i % 60 == 0) SDL_SetWindowSize(window, 480 + (i / 60) * 80, 360 + (i / 60) * 40);
        CHECK(render(r));
    }

    // Closing the window: pump says so from then on.
    CHECK_EQ(anqa_host_video_pump(), 0);
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = SDL_GetWindowID(window);
    CHECK(SDL_PushEvent(&close));
    CHECK_EQ(anqa_host_video_pump(), 1);
    CHECK_EQ(anqa_host_video_pump(), 1);

    r.vk.DestroyCommandPool(r.dev, pool, nullptr);
    r.vk.DestroyRenderPass(r.dev, r.rp, nullptr);
    anqa_host_video_stop();
    CHECK(api->video_vulkan() == nullptr);
    CHECK(host_window() == nullptr);  // stop closed the window

    // Teardown errors (leaked swapchains, semaphores) show at the next start.
    if (anqa_host_video_start_headless() == PHAL_OK) {
        CHECK_EQ(info_now().validation_errors, 0u);
        anqa_host_video_stop();
    }
    return check_result();
}
