// The PS1 runtime (#83, #84, ADR 0011), platform "ps1": libanqa_runtime_ps1.so. It builds the
// memory map, loads the user's BIOS from the imports root and runs it in the interpreter,
// showing black frames; the hardware comes next (#85 on). It reaches the device only through
// phal_api.
#include "cpu/interp.h"
#include "mem/bus.h"
#include "rt_plugin.h"

#include <memory>
#include <string>
#include <vector>

namespace {

using anqa::ps1::Bus;
using anqa::ps1::Interpreter;
using anqa::ps1::kBiosBytes;

// The user's BIOS dump, at the top of the imports root. For now the user copies it there
// under this name; the launcher's BIOS import (Phase 3) will name it.
constexpr const char kBiosPath[] = "ps1-bios.bin";
constexpr uint32_t kWidth = 640, kHeight = 480;
// shortcut: one instruction per cycle of the 33.8688 MHz CPU, one PS1 frame per host frame
// at 60 Hz; real timing and frame pacing come with the timers and VBlank (#85).
constexpr uint64_t kInstructionsPerFrame = 33868800 / 60;

const phal_api* host;
std::unique_ptr<Bus> bus;
std::unique_ptr<Interpreter> cpu;

void log_bus(void*, const char* message) { phal_logf(host, PHAL_LOG_WARN, "ps1 %s", message); }

// One command buffer that clears the frame to black and leaves it as phal.h asks.
struct Black {
    PFN_vkDestroyCommandPool DestroyCommandPool = nullptr;
    PFN_vkBeginCommandBuffer BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer EndCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
    PFN_vkCmdClearColorImage CmdClearColorImage = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
} black;

void black_destroy() {
    if (black.pool) black.DestroyCommandPool(black.dev, black.pool, nullptr);  // frees black.cmd
    black = Black{};
}

int black_create(const phal_vulkan& pv) {
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(pv.get_instance_proc_addr(pv.instance, "vkGetDeviceProcAddr"));
    if (!gdpa) return PHAL_ERR_UNSUPPORTED;
    const auto get = [&](const char* name) { return gdpa(pv.device, name); };
    auto create_pool = reinterpret_cast<PFN_vkCreateCommandPool>(get("vkCreateCommandPool"));
    auto allocate = reinterpret_cast<PFN_vkAllocateCommandBuffers>(get("vkAllocateCommandBuffers"));
    black.DestroyCommandPool = reinterpret_cast<PFN_vkDestroyCommandPool>(get("vkDestroyCommandPool"));
    black.BeginCommandBuffer = reinterpret_cast<PFN_vkBeginCommandBuffer>(get("vkBeginCommandBuffer"));
    black.EndCommandBuffer = reinterpret_cast<PFN_vkEndCommandBuffer>(get("vkEndCommandBuffer"));
    black.CmdPipelineBarrier = reinterpret_cast<PFN_vkCmdPipelineBarrier>(get("vkCmdPipelineBarrier"));
    black.CmdClearColorImage = reinterpret_cast<PFN_vkCmdClearColorImage>(get("vkCmdClearColorImage"));
    if (!create_pool || !allocate || !black.DestroyCommandPool || !black.BeginCommandBuffer ||
        !black.EndCommandBuffer || !black.CmdPipelineBarrier || !black.CmdClearColorImage) {
        black = Black{};
        return PHAL_ERR_UNSUPPORTED;
    }
    black.dev = pv.device;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = pv.queue_family;
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    if (create_pool(black.dev, &pci, nullptr, &black.pool) != VK_SUCCESS ||
        (cai.commandPool = black.pool, allocate(black.dev, &cai, &black.cmd)) != VK_SUCCESS) {
        black_destroy();
        return PHAL_ERR_NO_MEMORY;
    }
    return PHAL_OK;
}

VkImageMemoryBarrier barrier(VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src;
    b.dstAccessMask = dst;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return b;
}

// Records the clear into the begun frame and ends it: end_frame's result, or
// PHAL_ERR_NO_MEMORY if Vulkan fails first.
int black_frame(const phal_frame& frame) {
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (black.BeginCommandBuffer(black.cmd, &begin) != VK_SUCCESS) return PHAL_ERR_NO_MEMORY;
    const VkImageMemoryBarrier to_dst = barrier(frame.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                0, VK_ACCESS_TRANSFER_WRITE_BIT);
    black.CmdPipelineBarrier(black.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &to_dst);
    const VkClearColorValue color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    black.CmdClearColorImage(black.cmd, frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
    const VkImageMemoryBarrier to_src =
        barrier(frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    black.CmdPipelineBarrier(black.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &to_src);
    if (black.EndCommandBuffer(black.cmd) != VK_SUCCESS) return PHAL_ERR_NO_MEMORY;
    return host->video_end_frame(&black.cmd, 1);
}

// Reads the user's BIOS into the bus. Logs why it can't.
int load_bios() {
    phal_file* f = nullptr;
    int r = host->file_open(PHAL_ROOT_IMPORTS, kBiosPath, PHAL_OPEN_READ, &f);
    if (r != PHAL_OK) {
        phal_logf(host, PHAL_LOG_ERROR, "ps1: no BIOS: import your console's BIOS dump as %s (error %d)", kBiosPath, r);
        return r;
    }
    const int64_t size = host->file_size(f);
    std::vector<uint8_t> image;
    if (size == kBiosBytes) {
        image.resize(kBiosBytes);
        if (host->file_read_at(f, 0, image.data(), kBiosBytes) != kBiosBytes) r = PHAL_ERR_IO;
    } else if (size < 0) {
        r = static_cast<int>(size);
    }
    host->file_close(f);
    if (r != PHAL_OK) {
        phal_logf(host, PHAL_LOG_ERROR, "ps1: can't read %s (error %d)", kBiosPath, r);
        return r;
    }
    std::string err;
    if (size != kBiosBytes) {  // a wrong file isn't read at all
        err = "BIOS is " + std::to_string(size) + " bytes, not " + std::to_string(kBiosBytes);
    } else if (bus->load_bios(image, &err)) {
        phal_logf(host, PHAL_LOG_INFO, "ps1: BIOS loaded from %s", kBiosPath);
        return PHAL_OK;
    }
    phal_logf(host, PHAL_LOG_ERROR, "ps1: %s: %s", kBiosPath, err.c_str());
    return PHAL_ERR_INVALID;
}

int p_init(const phal_api* api) {
    host = api;
    return PHAL_OK;
}

int p_load(const rt_manifest* manifest, const char* module_path) {
    (void)manifest;
    (void)module_path;  // shortcut: no game module until game packs (#92); the interpreter runs everything
    bus = std::make_unique<Bus>(log_bus, nullptr);
    int r = load_bios();
    if (r != PHAL_OK) return r;
    cpu = std::make_unique<Interpreter>(*bus, log_bus, nullptr);  // at the BIOS's first instruction
    const phal_vulkan* pv = host->video_vulkan();
    if (!pv) return PHAL_ERR_STATE;
    r = black_create(*pv);
    if (r == PHAL_OK) r = host->video_configure(kWidth, kHeight);
    return r;  // shutdown frees what was made
}

int p_run_frame() {
    cpu->run(kInstructionsPerFrame);
    phal_frame frame{};
    frame.size = sizeof frame;
    int r = host->video_begin_frame(&frame);
    if (r == PHAL_OK) r = black_frame(frame);
    return r == PHAL_OK ? RT_FRAME_CONTINUE : r;
}

int p_save_state(void*, size_t*) { return PHAL_ERR_UNSUPPORTED; }
int p_load_state(const void*, size_t) { return PHAL_ERR_UNSUPPORTED; }

void p_shutdown() {
    black_destroy();  // every end_frame waited for the GPU
    if (cpu) {
        phal_logf(host, PHAL_LOG_INFO, "ps1: interpreter ran %llu instructions and %llu exceptions, ending at pc 0x%08x",
                  static_cast<unsigned long long>(cpu->instructions()),
                  static_cast<unsigned long long>(cpu->exceptions()), cpu->state().pc);
    }
    cpu.reset();
    bus.reset();
    host = nullptr;
}

const rt_plugin kPlugin = {
    PHAL_ABI_VERSION, static_cast<uint32_t>(sizeof(rt_plugin)), "ps1",
    p_init, p_load, p_run_frame, p_save_state, p_load_state, p_shutdown,
};

}  // namespace

RT_EXPORT const rt_plugin* rt_get_plugin(void) { return &kPlugin; }
