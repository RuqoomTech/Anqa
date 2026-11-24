// Video (ADR 0003, ADR 0008): the Vulkan instance and device, and the frame image plugins
// render into. Each finished frame is copied back to memory (#34); with a window it is also
// blitted to the swapchain and presented (video_window.cpp, #35). The loader is opened at
// run time, so nothing links libvulkan at build time (the aarch64 cross build has none).
#include "anqa_host.h"
#include "host_internal.h"
#include "video_internal.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace anqa {

void log_line(int32_t level, const char* fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    log(level, line);
}

int vk_result(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return PHAL_OK;
    log_line(PHAL_LOG_ERROR, "video: %s failed (VkResult %d)", what, static_cast<int>(r));
    switch (r) {
    case VK_ERROR_DEVICE_LOST: return PHAL_ERR_DEVICE_LOST;
    case VK_ERROR_OUT_OF_HOST_MEMORY:
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return PHAL_ERR_NO_MEMORY;
    case VK_ERROR_INITIALIZATION_FAILED:
    case VK_ERROR_INCOMPATIBLE_DRIVER:
    case VK_ERROR_LAYER_NOT_PRESENT:
    case VK_ERROR_EXTENSION_NOT_PRESENT:
    case VK_ERROR_FEATURE_NOT_PRESENT: return PHAL_ERR_UNSUPPORTED;
    default: return PHAL_ERR_INVALID;
    }
}

int memory_type(const Video& v, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < v.memory.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (v.memory.memoryTypes[i].propertyFlags & want) == want) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}  // namespace anqa

namespace {

using anqa::log_line;
using anqa::Video;
using anqa::vk_result;

#ifdef __ANDROID__
constexpr const char* kLoader = "libvulkan.so";
#else
constexpr const char* kLoader = "libvulkan.so.1";
#endif
[[maybe_unused]] constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

Video* g_video = nullptr;
// Since the process started, so errors reported while video stops still count at the next start.
std::atomic<uint64_t> g_validation_errors{0};

VKAPI_ATTR VkBool32 VKAPI_CALL on_validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT type,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    const bool error = severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    if (error) g_validation_errors.fetch_add(1);
    // The loader's own warnings (e.g. every driver VK_LOADER_DRIVERS_SELECT skips) are noise.
    if (!error && type == VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT) return VK_FALSE;
    const char* message = data && data->pMessage ? data->pMessage : "(no message)";
    try {
        // Whole: validation messages often run past a fixed buffer, VUID details at the end.
        anqa::log(error ? PHAL_LOG_ERROR : PHAL_LOG_WARN, (std::string("vulkan: ") + message).c_str());
    } catch (const std::bad_alloc&) {
        anqa::log(error ? PHAL_LOG_ERROR : PHAL_LOG_WARN, message);
    }
    return VK_FALSE;
}

bool has_extension(PFN_vkEnumerateInstanceExtensionProperties enumerate, const char* layer,
                   const char* name) {
    uint32_t count = 0;
    if (enumerate(layer, &count, nullptr) != VK_SUCCESS) return false;
    std::vector<VkExtensionProperties> list(count);
    if (enumerate(layer, &count, list.data()) != VK_SUCCESS) return false;
    for (const auto& e : list) {
        if (std::strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
}

[[maybe_unused]] bool has_layer(PFN_vkEnumerateInstanceLayerProperties enumerate, const char* name) {
    uint32_t count = 0;
    if (enumerate(&count, nullptr) != VK_SUCCESS) return false;
    std::vector<VkLayerProperties> list(count);
    if (enumerate(&count, list.data()) != VK_SUCCESS) return false;
    for (const auto& l : list) {
        if (std::strcmp(l.layerName, name) == 0) return true;
    }
    return false;
}

void destroy_frame(Video& v) {
    if (v.pixels) v.vkUnmapMemory(v.vk.device, v.readback_memory);
    if (v.readback) v.vkDestroyBuffer(v.vk.device, v.readback, nullptr);
    if (v.readback_memory) v.vkFreeMemory(v.vk.device, v.readback_memory, nullptr);
    if (v.view) v.vkDestroyImageView(v.vk.device, v.view, nullptr);
    if (v.image) v.vkDestroyImage(v.vk.device, v.image, nullptr);
    if (v.image_memory) v.vkFreeMemory(v.vk.device, v.image_memory, nullptr);
    v.pixels = nullptr;
    v.readback = VK_NULL_HANDLE;
    v.readback_memory = VK_NULL_HANDLE;
    v.view = VK_NULL_HANDLE;
    v.image = VK_NULL_HANDLE;
    v.image_memory = VK_NULL_HANDLE;
    v.width = v.height = 0;
    v.have_frame = false;
}

int create_frame(Video& v, uint32_t width, uint32_t height) {
    const VkDevice dev = v.vk.device;
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {width, height, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                VK_IMAGE_USAGE_TRANSFER_DST_BIT;  // as phal.h promises
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    int r = vk_result(v.vkCreateImage(dev, &ici, nullptr, &v.image), "vkCreateImage");
    if (r != PHAL_OK) return destroy_frame(v), r;

    VkMemoryRequirements req;
    v.vkGetImageMemoryRequirements(dev, v.image, &req);
    int type = memory_type(v, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type < 0) type = memory_type(v, req.memoryTypeBits, 0);
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = static_cast<uint32_t>(type);
    r = type < 0 ? PHAL_ERR_UNSUPPORTED
                 : vk_result(v.vkAllocateMemory(dev, &mai, nullptr, &v.image_memory), "vkAllocateMemory");
    if (r == PHAL_OK) r = vk_result(v.vkBindImageMemory(dev, v.image, v.image_memory, 0), "vkBindImageMemory");
    if (r != PHAL_OK) return destroy_frame(v), r;

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = v.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = ici.format;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    r = vk_result(v.vkCreateImageView(dev, &vci, nullptr, &v.view), "vkCreateImageView");
    if (r != PHAL_OK) return destroy_frame(v), r;

    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = VkDeviceSize{width} * height * 4;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    r = vk_result(v.vkCreateBuffer(dev, &bci, nullptr, &v.readback), "vkCreateBuffer");
    if (r != PHAL_OK) return destroy_frame(v), r;
    v.vkGetBufferMemoryRequirements(dev, v.readback, &req);
    constexpr VkMemoryPropertyFlags kVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    constexpr VkMemoryPropertyFlags kCoherent = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    type = memory_type(v, req.memoryTypeBits, kVisible | kCoherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (type < 0) type = memory_type(v, req.memoryTypeBits, kVisible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (type < 0) type = memory_type(v, req.memoryTypeBits, kVisible);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = static_cast<uint32_t>(type);
    r = type < 0 ? PHAL_ERR_UNSUPPORTED
                 : vk_result(v.vkAllocateMemory(dev, &mai, nullptr, &v.readback_memory), "vkAllocateMemory");
    if (r == PHAL_OK) r = vk_result(v.vkBindBufferMemory(dev, v.readback, v.readback_memory, 0), "vkBindBufferMemory");
    void* mapped = nullptr;
    if (r == PHAL_OK) r = vk_result(v.vkMapMemory(dev, v.readback_memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
    if (r != PHAL_OK) return destroy_frame(v), r;
    v.pixels = static_cast<const unsigned char*>(mapped);
    v.coherent = v.memory.memoryTypes[type].propertyFlags & kCoherent;

    // The plugin leaves the image in TRANSFER_SRC_OPTIMAL with its writes available to the
    // transfer stage (phal.h), and its command buffers come first in the same submission.
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    r = vk_result(v.vkBeginCommandBuffer(v.copy, &begin), "vkBeginCommandBuffer");
    if (r != PHAL_OK) return destroy_frame(v), r;
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    v.vkCmdCopyImageToBuffer(v.copy, v.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, v.readback, 1, &region);
    VkBufferMemoryBarrier to_host{};
    to_host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    to_host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_host.buffer = v.readback;
    to_host.size = VK_WHOLE_SIZE;
    v.vkCmdPipelineBarrier(v.copy, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0,
                           nullptr, 1, &to_host, 0, nullptr);
    r = vk_result(v.vkEndCommandBuffer(v.copy), "vkEndCommandBuffer");
    if (r != PHAL_OK) return destroy_frame(v), r;
    v.width = width;
    v.height = height;
    return PHAL_OK;
}

// Tears down whatever start got to, in reverse order. Start can stop half-way through
// loading functions, so every call checks its pointer.
void destroy(Video* v) {
    if (v->vk.device) {
        if (v->vkDeviceWaitIdle) {
            std::lock_guard<std::mutex> lock(v->queue_lock);  // see release_swapchain
            v->vkDeviceWaitIdle(v->vk.device);
        }
        anqa::window_destroy_device_objects(*v);
        destroy_frame(*v);  // frame objects exist only once every function loaded
        if (v->fence) v->vkDestroyFence(v->vk.device, v->fence, nullptr);
        if (v->pool) v->vkDestroyCommandPool(v->vk.device, v->pool, nullptr);
        if (v->vkDestroyDevice) v->vkDestroyDevice(v->vk.device, nullptr);
    }
    if (v->messenger) v->destroy_messenger(v->vk.instance, v->messenger, nullptr);
    anqa::window_destroy_surface(*v);
    if (v->vk.instance && v->vkDestroyInstance) v->vkDestroyInstance(v->vk.instance, nullptr);
    anqa::window_close(*v);
    if (v->lib) dlclose(v->lib);
    delete v;
}

// title is non-NULL for a window (#35), NULL for headless.
int start(Video& v, const char* title, uint32_t width, uint32_t height) {
    std::vector<const char*> extensions;
    if (title) {
        const int r = anqa::window_open(v, title, width, height, extensions);
        if (r != PHAL_OK) return r;
    }
    v.lib = dlopen(kLoader, RTLD_NOW | RTLD_LOCAL);
    if (!v.lib) {
        log_line(PHAL_LOG_WARN, "video: no Vulkan loader: %s", dlerror());
        return PHAL_ERR_UNSUPPORTED;
    }
    v.gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(v.lib, "vkGetInstanceProcAddr"));
    if (!v.gipa) return PHAL_ERR_UNSUPPORTED;
    auto version_fn = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(v.gipa(nullptr, "vkEnumerateInstanceVersion"));
    auto layers_fn = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(
        v.gipa(nullptr, "vkEnumerateInstanceLayerProperties"));
    auto extensions_fn = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        v.gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
    uint32_t version = VK_API_VERSION_1_0;
    if (version_fn) version_fn(&version);
    if (!layers_fn || !extensions_fn || version < VK_API_VERSION_1_1) {
        log_line(PHAL_LOG_WARN, "video: the Vulkan loader has no Vulkan 1.1");
        return PHAL_ERR_UNSUPPORTED;
    }

    // Validation in debug builds only (ADR 0003), when the layer is installed.
    const char* layer = nullptr;
    bool debug_utils = false;
#ifndef NDEBUG
    if (has_layer(layers_fn, kValidationLayer)) {
        layer = kValidationLayer;
    } else {
        log_line(PHAL_LOG_WARN, "video: %s is not installed; running without validation", kValidationLayer);
    }
#endif
    if (layer) {
        debug_utils = has_extension(extensions_fn, nullptr, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) ||
                      has_extension(extensions_fn, layer, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    VkDebugUtilsMessengerCreateInfoEXT mci{};
    mci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                      VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    mci.pfnUserCallback = on_validation;

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Anqa";
    app.pEngineName = "Anqa";
    app.apiVersion = VK_API_VERSION_1_1;  // ADR 0003
    if (debug_utils) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pNext = debug_utils ? &mci : nullptr;  // also reports during create and destroy
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = layer ? 1 : 0;
    ici.ppEnabledLayerNames = &layer;
    ici.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    ici.ppEnabledExtensionNames = extensions.data();
    auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(v.gipa(nullptr, "vkCreateInstance"));
    if (!create_instance) return PHAL_ERR_UNSUPPORTED;
    int r = vk_result(create_instance(&ici, nullptr, &v.vk.instance), "vkCreateInstance");
    if (r != PHAL_OK) return r;

#define ANQA_VK_LOAD_INSTANCE(name) \
    v.name = reinterpret_cast<PFN_##name>(v.gipa(v.vk.instance, #name)); \
    if (!v.name) return PHAL_ERR_UNSUPPORTED;
    ANQA_VK_INSTANCE_FNS(ANQA_VK_LOAD_INSTANCE)
#undef ANQA_VK_LOAD_INSTANCE
    if (debug_utils) {
        auto create_messenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            v.gipa(v.vk.instance, "vkCreateDebugUtilsMessengerEXT"));
        v.destroy_messenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            v.gipa(v.vk.instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (create_messenger && v.destroy_messenger) {
            r = vk_result(create_messenger(v.vk.instance, &mci, nullptr, &v.messenger),
                          "vkCreateDebugUtilsMessengerEXT");
            if (r != PHAL_OK) return r;
        }
    }
    // "On" only when errors are counted, so a test can't pass validation it never saw.
    v.validation = v.messenger != VK_NULL_HANDLE;
    if (layer && !v.validation) log_line(PHAL_LOG_WARN, "video: validation layer without debug_utils; errors not counted");
    if (title) {
        r = anqa::window_surface(v);
        if (r != PHAL_OK) return r;
    }

    // The first Vulkan 1.1 device with a graphics queue (graphics queues also do transfers)
    // that, with a window, can also present to it.
    uint32_t count = 0;
    r = vk_result(v.vkEnumeratePhysicalDevices(v.vk.instance, &count, nullptr), "vkEnumeratePhysicalDevices");
    if (r != PHAL_OK) return r;
    std::vector<VkPhysicalDevice> devices(count);
    r = vk_result(v.vkEnumeratePhysicalDevices(v.vk.instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
    if (r != PHAL_OK) return r;
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties props;
        v.vkGetPhysicalDeviceProperties(d, &props);
        if (props.apiVersion < VK_API_VERSION_1_1) continue;
        uint32_t families = 0;
        v.vkGetPhysicalDeviceQueueFamilyProperties(d, &families, nullptr);
        std::vector<VkQueueFamilyProperties> list(families);
        v.vkGetPhysicalDeviceQueueFamilyProperties(d, &families, list.data());
        for (uint32_t i = 0; i < families; ++i) {
            if (list[i].queueCount && (list[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
                (!title || anqa::window_can_present(v, d, i))) {
                v.vk.physical_device = d;
                v.vk.queue_family = i;
                v.props = props;
                break;
            }
        }
        if (v.vk.physical_device) break;
    }
    if (!v.vk.physical_device) {
        log_line(PHAL_LOG_WARN, "video: no Vulkan 1.1 device with a graphics queue%s",
                 title ? " that can present to the window" : "");
        return PHAL_ERR_UNSUPPORTED;
    }
    v.vkGetPhysicalDeviceMemoryProperties(v.vk.physical_device, &v.memory);

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = v.vk.queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    const char* swapchain_ext = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    dci.enabledExtensionCount = title ? 1 : 0;
    dci.ppEnabledExtensionNames = &swapchain_ext;
    r = vk_result(v.vkCreateDevice(v.vk.physical_device, &dci, nullptr, &v.vk.device), "vkCreateDevice");
    if (r != PHAL_OK) return r;
#define ANQA_VK_LOAD_DEVICE(name) \
    v.name = reinterpret_cast<PFN_##name>(v.vkGetDeviceProcAddr(v.vk.device, #name)); \
    if (!v.name) return PHAL_ERR_UNSUPPORTED;
    ANQA_VK_DEVICE_FNS(ANQA_VK_LOAD_DEVICE)
#undef ANQA_VK_LOAD_DEVICE
    v.vkGetDeviceQueue(v.vk.device, v.vk.queue_family, 0, &v.queue);

    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = v.vk.queue_family;
    r = vk_result(v.vkCreateCommandPool(v.vk.device, &pci, nullptr, &v.pool), "vkCreateCommandPool");
    if (r != PHAL_OK) return r;
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.commandPool = v.pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    r = vk_result(v.vkAllocateCommandBuffers(v.vk.device, &cai, &v.copy), "vkAllocateCommandBuffers");
    if (r != PHAL_OK) return r;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    r = vk_result(v.vkCreateFence(v.vk.device, &fci, nullptr, &v.fence), "vkCreateFence");
    if (r != PHAL_OK) return r;
    if (title) {
        r = anqa::window_device(v);
        if (r != PHAL_OK) return r;
    }

    v.vk.size = sizeof v.vk;
    v.vk.api_version = VK_API_VERSION_1_1;
    v.vk.get_instance_proc_addr = v.gipa;
    const uint32_t dv = v.props.driverVersion;
    log_line(PHAL_LOG_INFO, "video: %s, driver %u.%u.%u (0x%08x), validation %s", v.props.deviceName,
         dv >> 22, (dv >> 12) & 0x3ff, dv & 0xfff, dv, v.validation ? "on" : "off");
    return PHAL_OK;
}

}  // namespace

namespace anqa {

const phal_vulkan* video_vulkan() { return g_video ? &g_video->vk : nullptr; }

int video_configure(uint32_t width, uint32_t height) {
    if (!g_video || g_video->in_frame) return PHAL_ERR_STATE;
    Video& v = *g_video;
    const uint32_t max = v.props.limits.maxImageDimension2D;
    if (width == 0 || height == 0 || width > max || height > max) return PHAL_ERR_INVALID;
    destroy_frame(v);
    return create_frame(v, width, height);
}

int video_begin_frame(phal_frame* out) {
    if (!out) return PHAL_ERR_INVALID;
    if (!g_video || g_video->in_frame || !g_video->image) {
        clear_sized(out);
        return PHAL_ERR_STATE;
    }
    Video& v = *g_video;
    phal_frame f{};
    f.width = v.width;
    f.height = v.height;
    f.format = VK_FORMAT_R8G8B8A8_UNORM;
    f.image = v.image;
    f.view = v.view;
    f.index = v.index;
    fill_sized(out, f);
    v.in_frame = true;  // the image is free: the previous end_frame waited for the GPU
    return PHAL_OK;
}

int video_end_frame(const VkCommandBuffer* cmds, uint32_t count) {
    if (!g_video || !g_video->in_frame) return PHAL_ERR_STATE;
    if (!cmds || count == 0) return PHAL_ERR_INVALID;
    Video& v = *g_video;
    try {
        v.submit.reserve(std::size_t{count} + 1);  // + copy, so the push_back doesn't allocate
        v.submit.assign(cmds, cmds + count);
        v.submit.push_back(v.copy);
    } catch (const std::bad_alloc&) {
        return PHAL_ERR_NO_MEMORY;  // still in the frame: the plugin may retry
    }
    // With a window, the frame is also blitted to a swapchain image and presented. A window
    // problem (logged) only means this frame isn't shown: it still renders. Device loss is
    // reported after the submission, as for presents.
    uint32_t image = 0;
    bool present = false;
    bool wait = false;
    const int acquire = window_acquire(v, &image, &present, &wait);  // PHAL_OK without a window
    // The frame and its copy first; then the blit, the only work that waits for the image.
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si[2]{};
    si[0].sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si[0].commandBufferCount = static_cast<uint32_t>(v.submit.size());
    si[0].pCommandBuffers = v.submit.data();
    si[1].sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    if (wait) {
        si[1].waitSemaphoreCount = 1;
        si[1].pWaitSemaphores = &v.acquired;
        si[1].pWaitDstStageMask = &wait_stage;
    }
    if (present) {
        si[1].commandBufferCount = 1;
        si[1].pCommandBuffers = &v.blit;
        si[1].signalSemaphoreCount = 1;
        si[1].pSignalSemaphores = &v.rendered[image];
    }
    VkResult vr;
    {
        std::lock_guard<std::mutex> lock(v.queue_lock);
        vr = v.vkQueueSubmit(v.queue, wait ? 2 : 1, si, v.fence);
    }
    v.in_frame = false;
    int r = vk_result(vr, "vkQueueSubmit");
    if (r != PHAL_OK) return r;
    if (acquire == PHAL_ERR_DEVICE_LOST) return acquire;
    if (present) {
        r = window_present(v, image);
        if (r == PHAL_ERR_DEVICE_LOST) return r;
    }
    // Wait for the frame, its copy and blit; FIFO presents pace the loop. The CPU never runs
    // ahead, which also keeps the overlay's buffer (#43) free to rewrite before the next blit.
    // If the wait or reset fails the fence can't be reused, so no later frame could be
    // submitted: report the device as lost, and the runtime shuts down (phal.h).
    if (vk_result(v.vkWaitForFences(v.vk.device, 1, &v.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences") != PHAL_OK ||
        vk_result(v.vkResetFences(v.vk.device, 1, &v.fence), "vkResetFences") != PHAL_OK) {
        return PHAL_ERR_DEVICE_LOST;
    }
    if (!v.coherent) {
        VkMappedMemoryRange range{};
        range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        range.memory = v.readback_memory;
        range.size = VK_WHOLE_SIZE;
        r = vk_result(v.vkInvalidateMappedMemoryRanges(v.vk.device, 1, &range), "vkInvalidateMappedMemoryRanges");
        if (r != PHAL_OK) return r;
    }
    v.have_frame = true;
    ++v.index;
    return PHAL_OK;
}

int video_queue_submit(const VkSubmitInfo* submits, uint32_t count, VkFence fence) {
    if (!g_video) return PHAL_ERR_STATE;
    if (count && !submits) return PHAL_ERR_INVALID;
    std::lock_guard<std::mutex> lock(g_video->queue_lock);
    return vk_result(g_video->vkQueueSubmit(g_video->queue, count, submits, fence), "vkQueueSubmit");
}

}  // namespace anqa

namespace {

int start_video(const char* title, uint32_t width, uint32_t height) {
    if (g_video) return PHAL_ERR_STATE;
    Video* v = new (std::nothrow) Video;
    if (!v) return PHAL_ERR_NO_MEMORY;
    int r;
    try {
        r = start(*v, title, width, height);
    } catch (const std::bad_alloc&) {  // the device and layer lists; never through the C API
        r = PHAL_ERR_NO_MEMORY;
    }
    if (r != PHAL_OK) {
        destroy(v);
        return r;
    }
    g_video = v;
    anqa::pump_reset();  // a new run: an earlier quit request is over
    return PHAL_OK;
}

}  // namespace

namespace anqa {
bool video_windowed() { return g_video && g_video->window; }
void video_event(const SDL_Event& e) {
    if (video_windowed()) window_event(*g_video, e);
}
}  // namespace anqa

extern "C" int anqa_host_video_start_headless(void) { return start_video(nullptr, 0, 0); }

extern "C" int anqa_host_video_start_window(const char* title, uint32_t width, uint32_t height) {
    if (!title || width == 0 || height == 0) return PHAL_ERR_INVALID;
    return start_video(title, width, height);
}


extern "C" void anqa_host_video_stop(void) {
    if (!g_video) return;
    destroy(g_video);
    g_video = nullptr;
}

extern "C" int anqa_host_video_info(anqa_video_info* out) {
    if (!out) return PHAL_ERR_INVALID;
    if (!g_video) return PHAL_ERR_STATE;
    const Video& v = *g_video;
    *out = {};
    std::snprintf(out->device_name, sizeof out->device_name, "%s", v.props.deviceName);
    out->vendor_id = v.props.vendorID;
    out->device_id = v.props.deviceID;
    out->driver_version = v.props.driverVersion;
    out->api_version = v.props.apiVersion;
    out->validation = v.validation ? 1 : 0;
    out->validation_errors = g_validation_errors.load();
    if (v.swapchain) {
        out->window_width = v.extent.width;
        out->window_height = v.extent.height;
    }
    out->presents = v.presents;
    if (v.window) {
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(v.window));
        if (mode && mode->refresh_rate > 0) out->refresh_mhz = static_cast<uint32_t>(mode->refresh_rate * 1000.0f + 0.5f);
    }
    if (v.have_frame) {
        out->frame_width = v.width;
        out->frame_height = v.height;
    }
    return PHAL_OK;
}

extern "C" int anqa_host_video_overlay(const char* text) {
    if (!g_video) return PHAL_ERR_STATE;
    if (text && !anqa::overlay::valid(text)) return PHAL_ERR_INVALID;
    std::snprintf(g_video->overlay_text, sizeof g_video->overlay_text, "%s", text ? text : "");
    g_video->overlay_scale = 0;  // drawn again at the next frame
    return PHAL_OK;
}

extern "C" int anqa_host_video_read_frame(void* rgba, size_t size) {
    if (!g_video || !g_video->have_frame) return PHAL_ERR_STATE;
    const Video& v = *g_video;
    if (!rgba || size != std::size_t{v.width} * v.height * 4) return PHAL_ERR_INVALID;
    std::memcpy(rgba, v.pixels, size);
    return PHAL_OK;
}
