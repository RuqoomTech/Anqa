// The SDL window, its Vulkan surface and FIFO swapchain, and presenting each frame (#35,
// ADR 0007). Every function here does nothing for headless video.
#include "host_internal.h"
#include "video_internal.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cstring>
#include <new>

namespace anqa {
namespace {

bool device_has_extension(Video& v, VkPhysicalDevice d, const char* name) {
    uint32_t count = 0;
    if (v.vkEnumerateDeviceExtensionProperties(d, nullptr, &count, nullptr) != VK_SUCCESS) return false;
    std::vector<VkExtensionProperties> list(count);
    if (v.vkEnumerateDeviceExtensionProperties(d, nullptr, &count, list.data()) != VK_SUCCESS) return false;
    for (const auto& e : list) {
        if (std::strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
}

void destroy_semaphores(Video& v) {
    for (VkSemaphore s : v.rendered) v.vkDestroySemaphore(v.vk.device, s, nullptr);
    v.rendered.clear();
}

// Drops the swapchain, e.g. while minimised. The device must be idle with respect to it.
void release_swapchain(Video& v) {
    if (!v.swapchain) return;
    {
        // Presents may still read its images. Waiting for the device uses its queue, which
        // video_queue_submit may be using on another thread.
        std::lock_guard<std::mutex> lock(v.queue_lock);
        v.vkDeviceWaitIdle(v.vk.device);
    }
    destroy_semaphores(v);
    v.vkDestroySwapchainKHR(v.vk.device, v.swapchain, nullptr);
    v.swapchain = VK_NULL_HANDLE;
    v.swap_images.clear();
    v.extent = {};
}

// A swapchain the size of the window's pixels, or none while it is minimised, hidden or empty.
int create_swapchain(Video& v) {
    v.recreate = false;
    int w = 0;
    int h = 0;
    const bool unseen = SDL_GetWindowFlags(v.window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN);
    if (unseen || !SDL_GetWindowSizeInPixels(v.window, &w, &h) || w <= 0 || h <= 0) {
        release_swapchain(v);
        return PHAL_OK;
    }
    // Android destroys the window's surface while the app is in the background, so these calls
    // are often the first to find it lost: the next frame then makes a new one (#41).
    const auto surface_result = [&v](VkResult vr, const char* what) {
        if (vr == VK_ERROR_SURFACE_LOST_KHR) v.surface_lost = true;
        return vk_result(vr, what);
    };
    VkSurfaceCapabilitiesKHR caps;
    int r = surface_result(v.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(v.vk.physical_device, v.surface, &caps),
                           "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    if (r != PHAL_OK) return r;
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {  // the surface takes the swapchain's size
        extent.width = std::clamp(static_cast<uint32_t>(w), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<uint32_t>(h), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) {
        release_swapchain(v);
        return PHAL_OK;
    }
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        log_line(PHAL_LOG_ERROR, "video: the window's swapchain images can't be blitted to");
        return PHAL_ERR_UNSUPPORTED;
    }

    // UNORM, so the frame's 8-bit values reach the screen unchanged. Both formats can be
    // blitted to on every Vulkan device.
    uint32_t count = 0;
    r = surface_result(v.vkGetPhysicalDeviceSurfaceFormatsKHR(v.vk.physical_device, v.surface, &count, nullptr),
                       "vkGetPhysicalDeviceSurfaceFormatsKHR");
    if (r != PHAL_OK) return r;
    std::vector<VkSurfaceFormatKHR> formats(count);
    r = surface_result(v.vkGetPhysicalDeviceSurfaceFormatsKHR(v.vk.physical_device, v.surface, &count, formats.data()),
                       "vkGetPhysicalDeviceSurfaceFormatsKHR");
    if (r != PHAL_OK) return r;
    const VkSurfaceFormatKHR* format = nullptr;
    for (const auto& f : formats) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            format = &f;
            break;
        }
    }
    if (!format) {
        log_line(PHAL_LOG_ERROR, "video: the window offers no B8G8R8A8 or R8G8B8A8 UNORM format");
        return PHAL_ERR_UNSUPPORTED;
    }

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = v.surface;
    sci.minImageCount = caps.minImageCount + 1;
    if (caps.maxImageCount && sci.minImageCount > caps.maxImageCount) sci.minImageCount = caps.maxImageCount;
    sci.imageFormat = format->format;
    sci.imageColorSpace = format->colorSpace;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = present_transform(caps);
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & sci.compositeAlpha)) {  // some surfaces only offer another
        sci.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
            caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1));
    }
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;  // vsync; every device has it
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = v.swapchain;
    VkSwapchainKHR fresh = VK_NULL_HANDLE;
    r = surface_result(v.vkCreateSwapchainKHR(v.vk.device, &sci, nullptr, &fresh), "vkCreateSwapchainKHR");
    release_swapchain(v);  // retired by the create, whether it worked or not
    if (r != PHAL_OK) return r;
    v.swapchain = fresh;
    v.extent = extent;
    v.unrotated = sci.preTransform != caps.currentTransform;
    v.swap_format = format->format;

    r = vk_result(v.vkGetSwapchainImagesKHR(v.vk.device, v.swapchain, &count, nullptr), "vkGetSwapchainImagesKHR");
    if (r == PHAL_OK) {
        v.swap_images.resize(count);
        v.rendered.reserve(count);  // so the push_back below can't throw and leak a semaphore
        r = vk_result(v.vkGetSwapchainImagesKHR(v.vk.device, v.swapchain, &count, v.swap_images.data()),
                      "vkGetSwapchainImagesKHR");
    }
    VkSemaphoreCreateInfo semi{};
    semi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (uint32_t i = 0; r == PHAL_OK && i < count; ++i) {
        VkSemaphore s = VK_NULL_HANDLE;
        r = vk_result(v.vkCreateSemaphore(v.vk.device, &semi, nullptr, &s), "vkCreateSemaphore");
        if (r == PHAL_OK) v.rendered.push_back(s);
    }
    if (r != PHAL_OK) {
        release_swapchain(v);
        return r;
    }
    log_line(PHAL_LOG_INFO, "video: swapchain %ux%u, %u images", extent.width, extent.height, count);
    return PHAL_OK;
}

// The counter's box (#43), copied into the image's top-left corner after the blit, as much of
// it as fits. The box is drawn again only when the text or the window's scale changes; the
// buffer is free to write, since every end_frame waits for the GPU.
void record_overlay(Video& v, VkImage dst, VkImageMemoryBarrier& barrier) {
    const std::size_t n = std::strlen(v.overlay_text);
    if (n == 0 || !v.overlay_pixels) return;
    const uint32_t scale = overlay::scale_for(v.extent.width, v.extent.height);
    if (scale != v.overlay_scale) {
        overlay::draw(v.overlay_text, scale, v.overlay_pixels);
        v.overlay_scale = scale;
    }
    // Clear of rounded corners, and below the status bar Android draws over the app (on the
    // S26 Ultra about 110 px; 16 font pixels there are 128).
    const uint32_t x = 6 * scale;
    const uint32_t y = 16 * scale;
    const uint32_t w = overlay::clipped(overlay::box_width(n, scale), x, v.extent.width);
    const uint32_t h = overlay::clipped(overlay::box_height(scale), y, v.extent.height);
    if (w == 0 || h == 0) return;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;  // after the blit's writes
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    v.vkCmdPipelineBarrier(v.blit, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                           0, nullptr, 1, &barrier);
    VkBufferImageCopy region{};
    region.bufferRowLength = overlay::box_width(n, scale);  // the box's rows, even when clipped
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {static_cast<int32_t>(x), static_cast<int32_t>(y), 0};
    region.imageExtent = {w, h, 1};
    v.vkCmdCopyBufferToImage(v.blit, v.overlay_buffer, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

// Clears the swapchain image to black and scales the frame into it, keeping its aspect ratio,
// then adds the overlay.
int record_blit(Video& v, uint32_t image) {
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    int r = vk_result(v.vkBeginCommandBuffer(v.blit, &begin), "vkBeginCommandBuffer");
    if (r != PHAL_OK) return r;
    const VkImage dst = v.swap_images[image];
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = dst;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    // After the acquire semaphore, which the submission waits on at the transfer stage.
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    v.vkCmdPipelineBarrier(v.blit, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                           0, nullptr, 1, &barrier);
    const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
    v.vkCmdClearColorImage(v.blit, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &barrier.subresourceRange);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;  // the blit writes after the clear
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    v.vkCmdPipelineBarrier(v.blit, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                           0, nullptr, 1, &barrier);

    // The largest rectangle with the frame's aspect ratio, centred.
    const uint64_t fw = v.width, fh = v.height, ew = v.extent.width, eh = v.extent.height;
    uint64_t dw = ew, dh = eh;
    if (ew * fh <= eh * fw) {
        dh = std::max<uint64_t>(1, ew * fh / fw);
    } else {
        dw = std::max<uint64_t>(1, eh * fw / fh);
    }
    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {static_cast<int32_t>(fw), static_cast<int32_t>(fh), 1};
    region.dstSubresource = region.srcSubresource;
    region.dstOffsets[0] = {static_cast<int32_t>((ew - dw) / 2), static_cast<int32_t>((eh - dh) / 2), 0};
    region.dstOffsets[1] = {static_cast<int32_t>((ew - dw) / 2 + dw), static_cast<int32_t>((eh - dh) / 2 + dh), 1};
    v.vkCmdBlitImage(v.blit, v.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     1, &region, VK_FILTER_LINEAR);

    record_overlay(v, dst, barrier);

    barrier.dstAccessMask = 0;  // the present waits on a semaphore, which makes the writes visible
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    v.vkCmdPipelineBarrier(v.blit, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                           nullptr, 0, nullptr, 1, &barrier);
    return vk_result(v.vkEndCommandBuffer(v.blit), "vkEndCommandBuffer");
}

}  // namespace

int window_open(Video& v, const char* title, uint32_t width, uint32_t height, std::vector<const char*>& extensions) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        log_line(PHAL_LOG_WARN, "video: no SDL video: %s", SDL_GetError());
        return PHAL_ERR_UNSUPPORTED;
    }
    v.sdl_video = true;
    const int w = static_cast<int>(std::min<uint32_t>(width, INT32_MAX));
    const int h = static_cast<int>(std::min<uint32_t>(height, INT32_MAX));
    v.window = SDL_CreateWindow(title, w, h, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!v.window) {
        log_line(PHAL_LOG_WARN, "video: no Vulkan window: %s", SDL_GetError());
        return PHAL_ERR_UNSUPPORTED;
    }
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) {
        log_line(PHAL_LOG_WARN, "video: no Vulkan surface for the window: %s", SDL_GetError());
        return PHAL_ERR_UNSUPPORTED;
    }
    extensions.insert(extensions.end(), names, names + count);
    log_line(PHAL_LOG_INFO, "video: window on SDL's %s driver", SDL_GetCurrentVideoDriver());
    return PHAL_OK;
}

int window_surface(Video& v) {
#define ANQA_VK_LOAD_SURFACE(name) \
    v.name = reinterpret_cast<PFN_##name>(v.gipa(v.vk.instance, #name)); \
    if (!v.name) return PHAL_ERR_UNSUPPORTED;
    ANQA_VK_SURFACE_FNS(ANQA_VK_LOAD_SURFACE)
#undef ANQA_VK_LOAD_SURFACE
    if (!SDL_Vulkan_CreateSurface(v.window, v.vk.instance, nullptr, &v.surface)) {
        log_line(PHAL_LOG_WARN, "video: no Vulkan surface for the window: %s", SDL_GetError());
        return PHAL_ERR_UNSUPPORTED;
    }
    return PHAL_OK;
}

bool window_can_present(Video& v, VkPhysicalDevice d, uint32_t family) {
    VkBool32 supported = VK_FALSE;
    return device_has_extension(v, d, VK_KHR_SWAPCHAIN_EXTENSION_NAME) &&
           v.vkGetPhysicalDeviceSurfaceSupportKHR(d, family, v.surface, &supported) == VK_SUCCESS && supported;
}

int window_device(Video& v) {
#define ANQA_VK_LOAD_SWAPCHAIN(name) \
    v.name = reinterpret_cast<PFN_##name>(v.vkGetDeviceProcAddr(v.vk.device, #name)); \
    if (!v.name) return PHAL_ERR_UNSUPPORTED;
    ANQA_VK_SWAPCHAIN_FNS(ANQA_VK_LOAD_SWAPCHAIN)
#undef ANQA_VK_LOAD_SWAPCHAIN
    VkSemaphoreCreateInfo semi{};
    semi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    int r = vk_result(v.vkCreateSemaphore(v.vk.device, &semi, nullptr, &v.acquired), "vkCreateSemaphore");
    if (r != PHAL_OK) return r;
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.commandPool = v.pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    r = vk_result(v.vkAllocateCommandBuffers(v.vk.device, &cai, &v.blit), "vkAllocateCommandBuffers");
    if (r != PHAL_OK) return r;
    // The overlay's buffer, for the largest box. Host-coherent, which every device has for
    // host-visible memory, so writes need no flush.
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = overlay::kMaxBytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    r = vk_result(v.vkCreateBuffer(v.vk.device, &bci, nullptr, &v.overlay_buffer), "vkCreateBuffer");
    if (r != PHAL_OK) return r;
    VkMemoryRequirements req;
    v.vkGetBufferMemoryRequirements(v.vk.device, v.overlay_buffer, &req);
    const int type = memory_type(v, req.memoryTypeBits,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type < 0) return PHAL_ERR_UNSUPPORTED;
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = static_cast<uint32_t>(type);
    r = vk_result(v.vkAllocateMemory(v.vk.device, &mai, nullptr, &v.overlay_memory), "vkAllocateMemory");
    if (r == PHAL_OK) {
        r = vk_result(v.vkBindBufferMemory(v.vk.device, v.overlay_buffer, v.overlay_memory, 0), "vkBindBufferMemory");
    }
    void* mapped = nullptr;
    if (r == PHAL_OK) {
        r = vk_result(v.vkMapMemory(v.vk.device, v.overlay_memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
    }
    if (r != PHAL_OK) return r;
    v.overlay_pixels = static_cast<uint8_t*>(mapped);
    return create_swapchain(v);
}

// A lost surface can't be used again, so retrying the swapchain on it never works (Vulkan
// WSI): the window gets a new one. On failure surface_lost stays set and the next frame retries.
static int recreate_surface(Video& v) {
    release_swapchain(v);  // a swapchain can't outlive its surface
    window_destroy_surface(v);
    if (!SDL_Vulkan_CreateSurface(v.window, v.vk.instance, nullptr, &v.surface)) {
        log_line(PHAL_LOG_ERROR, "video: no new Vulkan surface for the window: %s", SDL_GetError());
        return PHAL_ERR_IO;
    }
    VkBool32 supported = VK_FALSE;
    const int r = vk_result(v.vkGetPhysicalDeviceSurfaceSupportKHR(v.vk.physical_device, v.vk.queue_family,
                                                                   v.surface, &supported),
                            "vkGetPhysicalDeviceSurfaceSupportKHR");
    if (r != PHAL_OK) return r;
    if (!supported) {
        log_line(PHAL_LOG_ERROR, "video: the device can't present to the window's new surface");
        return PHAL_ERR_UNSUPPORTED;
    }
    v.surface_lost = false;
    v.recreate = true;
    return PHAL_OK;
}

int window_acquire(Video& v, uint32_t* image, bool* present, bool* wait) {
    *present = false;
    *wait = false;
    if (!v.window) return PHAL_OK;
    if (v.surface_lost) {
        const int r = recreate_surface(v);
        if (r != PHAL_OK) return r;
    }
    if (v.recreate || !v.swapchain) {
        int r;
        try {
            r = create_swapchain(v);
        } catch (const std::bad_alloc&) {  // never across the C ABI; the rebuild retry cleans up
            r = PHAL_ERR_NO_MEMORY;
        }
        if (r != PHAL_OK) {
            v.recreate = true;  // try again next frame, not only after the next resize
            return r;
        }
    }
    if (!v.swapchain) return PHAL_OK;  // minimised or hidden: the frame renders but isn't shown
    // One acquire semaphore is enough: end_frame waits for each frame's submission, which
    // waited on it, before the next acquire.
    const VkResult vr = v.vkAcquireNextImageKHR(v.vk.device, v.swapchain, UINT64_MAX, v.acquired, VK_NULL_HANDLE, image);
    if (vr == VK_ERROR_OUT_OF_DATE_KHR) {  // resized under us: shown again from the next frame
        v.recreate = true;
        return PHAL_OK;
    }
    if (vr == VK_SUBOPTIMAL_KHR) {
        if (rebuild_on_suboptimal(v)) v.recreate = true;  // still presentable; replaced after this frame
    } else if (vr != VK_SUCCESS) {
        v.recreate = true;
        if (vr == VK_ERROR_SURFACE_LOST_KHR) v.surface_lost = true;
        return vk_result(vr, "vkAcquireNextImageKHR");
    }
    *wait = true;
    const int r = record_blit(v, *image);
    if (r != PHAL_OK) {
        v.recreate = true;  // the rebuild gives back the image this frame doesn't present
        return r;
    }
    *present = true;
    return PHAL_OK;
}

int window_present(Video& v, uint32_t image) {
    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &v.rendered[image];
    pi.swapchainCount = 1;
    pi.pSwapchains = &v.swapchain;
    pi.pImageIndices = &image;
    VkResult vr;
    {
        std::lock_guard<std::mutex> lock(v.queue_lock);
        vr = v.vkQueuePresentKHR(v.queue, &pi);
    }
    if (vr == VK_SUCCESS || vr == VK_SUBOPTIMAL_KHR) ++v.presents;
    if (vr == VK_SUBOPTIMAL_KHR) {
        if (rebuild_on_suboptimal(v)) v.recreate = true;
        return PHAL_OK;
    }
    if (vr == VK_ERROR_OUT_OF_DATE_KHR) {
        v.recreate = true;
        return PHAL_OK;
    }
    if (vr != VK_SUCCESS) v.recreate = true;  // try a new swapchain next frame
    if (vr == VK_ERROR_SURFACE_LOST_KHR) v.surface_lost = true;  // and a new surface for it
    return vk_result(vr, "vkQueuePresentKHR");
}

void window_event(Video& v, const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_MAXIMIZED: v.recreate = true; break;
    default: break;
    }
}

void window_destroy_device_objects(Video& v) {
    if (v.swapchain) release_swapchain(v);  // exists only once every function loaded
    if (v.acquired) v.vkDestroySemaphore(v.vk.device, v.acquired, nullptr);
    v.acquired = VK_NULL_HANDLE;
    if (v.overlay_buffer) v.vkDestroyBuffer(v.vk.device, v.overlay_buffer, nullptr);
    if (v.overlay_memory) v.vkFreeMemory(v.vk.device, v.overlay_memory, nullptr);  // unmaps it
    v.overlay_buffer = VK_NULL_HANDLE;
    v.overlay_memory = VK_NULL_HANDLE;
    v.overlay_pixels = nullptr;
    v.overlay_scale = 0;
}

void window_destroy_surface(Video& v) {
    if (v.surface && v.vkDestroySurfaceKHR) v.vkDestroySurfaceKHR(v.vk.instance, v.surface, nullptr);
    v.surface = VK_NULL_HANDLE;
}

void window_close(Video& v) {
    if (v.window) SDL_DestroyWindow(v.window);
    v.window = nullptr;
    if (v.sdl_video) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    v.sdl_video = false;
}

}  // namespace anqa
