// Video (ADR 0003, ADR 0008): the Vulkan instance and device, and the frame image plugins
// render into. Headless for now: each finished frame is copied back to memory (#34); the
// window and swapchain come with #35. The loader is opened at run time, so nothing links
// libvulkan at build time (the aarch64 cross build has none).
#include "anqa_host.h"
#include "host_internal.h"

#include <dlfcn.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#define ANQA_VK_INSTANCE_FNS(X)                                                          \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties)  \
    X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define ANQA_VK_DEVICE_FNS(X)                                                                    \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit)                  \
    X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory)      \
    X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateBuffer) X(vkDestroyBuffer)              \
    X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkAllocateMemory) X(vkFreeMemory)   \
    X(vkMapMemory) X(vkUnmapMemory) X(vkInvalidateMappedMemoryRanges) X(vkCreateCommandPool)     \
    X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)                  \
    X(vkEndCommandBuffer) X(vkCmdCopyImageToBuffer) X(vkCmdPipelineBarrier) X(vkCreateFence)     \
    X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences)

namespace {

#ifdef __ANDROID__
constexpr const char* kLoader = "libvulkan.so";
#else
constexpr const char* kLoader = "libvulkan.so.1";
#endif
constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

struct Video {
    void* lib = nullptr;
    PFN_vkGetInstanceProcAddr gipa = nullptr;
#define ANQA_VK_MEMBER(name) PFN_##name name = nullptr;
    ANQA_VK_INSTANCE_FNS(ANQA_VK_MEMBER)
    ANQA_VK_DEVICE_FNS(ANQA_VK_MEMBER)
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
};

Video* g_video = nullptr;
// Since the process started, so errors reported while video stops still count at the next start.
std::atomic<uint64_t> g_validation_errors{0};

void log_line(int32_t level, const char* fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    anqa::log(level, line);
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

bool has_layer(PFN_vkEnumerateInstanceLayerProperties enumerate, const char* name) {
    uint32_t count = 0;
    if (enumerate(&count, nullptr) != VK_SUCCESS) return false;
    std::vector<VkLayerProperties> list(count);
    if (enumerate(&count, list.data()) != VK_SUCCESS) return false;
    for (const auto& l : list) {
        if (std::strcmp(l.layerName, name) == 0) return true;
    }
    return false;
}

// The first memory type allowed by `bits` with all of `want`, or -1.
int memory_type(const Video& v, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < v.memory.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (v.memory.memoryTypes[i].propertyFlags & want) == want) {
            return static_cast<int>(i);
        }
    }
    return -1;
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

// Tears down whatever start_headless got to, in reverse order. Start can stop half-way
// through loading functions, so every call checks its pointer.
void destroy(Video* v) {
    if (v->vk.device) {
        if (v->vkDeviceWaitIdle) v->vkDeviceWaitIdle(v->vk.device);
        destroy_frame(*v);  // frame objects exist only once every function loaded
        if (v->fence) v->vkDestroyFence(v->vk.device, v->fence, nullptr);
        if (v->pool) v->vkDestroyCommandPool(v->vk.device, v->pool, nullptr);
        if (v->vkDestroyDevice) v->vkDestroyDevice(v->vk.device, nullptr);
    }
    if (v->messenger) v->destroy_messenger(v->vk.instance, v->messenger, nullptr);
    if (v->vk.instance && v->vkDestroyInstance) v->vkDestroyInstance(v->vk.instance, nullptr);
    if (v->lib) dlclose(v->lib);
    delete v;
}

int start(Video& v) {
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
    const char* extension = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pNext = debug_utils ? &mci : nullptr;  // also reports during create and destroy
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = layer ? 1 : 0;
    ici.ppEnabledLayerNames = &layer;
    ici.enabledExtensionCount = debug_utils ? 1 : 0;
    ici.ppEnabledExtensionNames = &extension;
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

    // The first Vulkan 1.1 device with a graphics queue (graphics queues also do transfers).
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
            if (list[i].queueCount && (list[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                v.vk.physical_device = d;
                v.vk.queue_family = i;
                v.props = props;
                break;
            }
        }
        if (v.vk.physical_device) break;
    }
    if (!v.vk.physical_device) {
        log_line(PHAL_LOG_WARN, "video: no Vulkan 1.1 device with a graphics queue");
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
        v.submit.assign(cmds, cmds + count);
        v.submit.push_back(v.copy);
    } catch (const std::bad_alloc&) {
        return PHAL_ERR_NO_MEMORY;  // still in the frame: the plugin may retry
    }
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = static_cast<uint32_t>(v.submit.size());
    si.pCommandBuffers = v.submit.data();
    VkResult vr;
    {
        std::lock_guard<std::mutex> lock(v.queue_lock);
        vr = v.vkQueueSubmit(v.queue, 1, &si, v.fence);
    }
    v.in_frame = false;
    int r = vk_result(vr, "vkQueueSubmit");
    if (r != PHAL_OK) return r;
    // Headless: wait for the frame and its copy. With a swapchain (#35) this becomes the present.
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

extern "C" int anqa_host_video_start_headless(void) {
    if (g_video) return PHAL_ERR_STATE;
    Video* v = new (std::nothrow) Video;
    if (!v) return PHAL_ERR_NO_MEMORY;
    int r;
    try {
        r = start(*v);
    } catch (const std::bad_alloc&) {  // the device and layer lists; never through the C API
        r = PHAL_ERR_NO_MEMORY;
    }
    if (r != PHAL_OK) {
        destroy(v);
        return r;
    }
    g_video = v;
    return PHAL_OK;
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
    return PHAL_OK;
}

extern "C" int anqa_host_video_read_frame(void* rgba, size_t size) {
    if (!g_video || !g_video->have_frame) return PHAL_ERR_STATE;
    const Video& v = *g_video;
    if (!rgba || size != std::size_t{v.width} * v.height * 4) return PHAL_ERR_INVALID;
    std::memcpy(rgba, v.pixels, size);
    return PHAL_OK;
}
