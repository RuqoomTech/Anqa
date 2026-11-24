// Video state shared by video.cpp (instance, device, frames, headless) and video_window.cpp
// (SDL window, swapchain, present). Host-internal.
#pragma once

#include "overlay.h"
#include "phal.h"

#include <mutex>
#include <vector>

struct SDL_Window;
union SDL_Event;

#define ANQA_VK_INSTANCE_FNS(X)                                                          \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties)  \
    X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define ANQA_VK_DEVICE_FNS(X)                                                                    \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit)                  \
    X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory)      \
    X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateBuffer) X(vkDestroyBuffer)              \
    X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkAllocateMemory) X(vkFreeMemory)   \
    X(vkMapMemory) X(vkUnmapMemory) X(vkInvalidateMappedMemoryRanges) X(vkCreateCommandPool)     \
    X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)                  \
    X(vkEndCommandBuffer) X(vkCmdCopyImageToBuffer) X(vkCmdPipelineBarrier) X(vkCreateFence)     \
    X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences)
// Window mode only (VK_KHR_surface, VK_KHR_swapchain).
#define ANQA_VK_SURFACE_FNS(X)                                                \
    X(vkDestroySurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR)            \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR)
#define ANQA_VK_SWAPCHAIN_FNS(X)                                                             \
    X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR)              \
    X(vkAcquireNextImageKHR) X(vkQueuePresentKHR) X(vkCreateSemaphore) X(vkDestroySemaphore) \
    X(vkCmdBlitImage) X(vkCmdClearColorImage) X(vkCmdCopyBufferToImage)

namespace anqa {

struct Video {
    void* lib = nullptr;
    PFN_vkGetInstanceProcAddr gipa = nullptr;
#define ANQA_VK_MEMBER(name) PFN_##name name = nullptr;
    ANQA_VK_INSTANCE_FNS(ANQA_VK_MEMBER)
    ANQA_VK_DEVICE_FNS(ANQA_VK_MEMBER)
    ANQA_VK_SURFACE_FNS(ANQA_VK_MEMBER)
    ANQA_VK_SWAPCHAIN_FNS(ANQA_VK_MEMBER)
#undef ANQA_VK_MEMBER
    PFN_vkDestroyDebugUtilsMessengerEXT destroy_messenger = nullptr;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    bool validation = false;

    phal_vulkan vk{};  // what plugins see
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkQueue queue = VK_NULL_HANDLE;
    std::mutex queue_lock;  // Vulkan requires queue submissions to be serialised
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer copy = VK_NULL_HANDLE;  // frame image to readback, recorded per configure
    VkFence fence = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> submit;  // reused by end_frame

    // The frame image and its readback buffer, from video_configure on.
    uint32_t width = 0;
    uint32_t height = 0;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory image_memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkBuffer readback = VK_NULL_HANDLE;
    VkDeviceMemory readback_memory = VK_NULL_HANDLE;
    const unsigned char* pixels = nullptr;  // mapped readback
    bool coherent = true;
    bool in_frame = false;
    bool have_frame = false;  // a frame ended since the last configure
    uint64_t index = 0;

    // Window mode (#35). All empty when headless.
    SDL_Window* window = nullptr;
    bool sdl_video = false;  // we started SDL's video subsystem
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;  // none while minimised
    VkFormat swap_format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    std::vector<VkImage> swap_images;
    std::vector<VkSemaphore> rendered;  // per swapchain image: its blit is done, present may read it
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkCommandBuffer blit = VK_NULL_HANDLE;  // frame image to swapchain image, recorded per frame
    bool recreate = false;
    bool surface_lost = false;  // VK_ERROR_SURFACE_LOST_KHR: the window needs a new surface
    bool unrotated = false;     // the swapchain skips the surface's rotation (see present_transform)
    uint64_t presents = 0;
    // The on-screen counter (#43, overlay.h): its text, and the box drawn in a mapped buffer
    // that is copied onto each swapchain image. scale 0: not drawn for the current text yet.
    char overlay_text[overlay::kMaxChars + 1] = {};
    uint32_t overlay_scale = 0;
    VkBuffer overlay_buffer = VK_NULL_HANDLE;
    VkDeviceMemory overlay_memory = VK_NULL_HANDLE;
    uint8_t* overlay_pixels = nullptr;
};

// The swapchain's transform: IDENTITY whenever the surface allows it, so the system compositor
// rotates the image (Android in landscape) and the blit, which can't rotate, never has to.
// Otherwise the surface's own.
inline VkSurfaceTransformFlagBitsKHR present_transform(const VkSurfaceCapabilitiesKHR& caps) {
    return (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                                                                               : caps.currentTransform;
}

// Whether VK_SUBOPTIMAL_KHR from acquire or present should rebuild the swapchain. Not for an
// unrotated one: Android (10 and later) reports it every frame then, and a rebuild changes
// nothing. Size changes still arrive as window events, and OUT_OF_DATE still rebuilds.
inline bool rebuild_on_suboptimal(const Video& v) { return !v.unrotated; }

void log_line(int32_t level, const char* fmt, ...);
int vk_result(VkResult r, const char* what);
// The first memory type allowed by `bits` with all of `want`, or -1.
int memory_type(const Video& v, uint32_t bits, VkMemoryPropertyFlags want);

// video_window.cpp. Before the instance: starts SDL video, opens the window and appends the
// instance extensions its surface needs.
int window_open(Video& v, const char* title, uint32_t width, uint32_t height,
                std::vector<const char*>& extensions);
int window_surface(Video& v);  // after the instance
// Whether this family of d can present to the surface and d has VK_KHR_swapchain.
bool window_can_present(Video& v, VkPhysicalDevice d, uint32_t family);
int window_device(Video& v);  // after the device: functions, semaphore, blit command buffer
// Per frame, before the submission: (re)creates the swapchain if needed, acquires an image and
// records the blit into it. *present says whether this frame is shown (not while minimised);
// *wait, whether `acquired` was signalled, so the submission must wait on it (even on error).
int window_acquire(Video& v, uint32_t* image, bool* present, bool* wait);
int window_present(Video& v, uint32_t image);  // after the submission
void window_event(Video& v, const SDL_Event& e);  // resize, minimise and the like, from anqa_host_pump
void window_destroy_device_objects(Video& v);  // before vkDestroyDevice
void window_destroy_surface(Video& v);  // before vkDestroyInstance
void window_close(Video& v);  // after it

}  // namespace anqa
