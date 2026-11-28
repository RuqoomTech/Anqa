// The PS1 runtime (#83, #84, #85, ADR 0011), platform "ps1": libanqa_runtime_ps1.so. It loads
// the user's BIOS from the imports root and runs the system (CPU, interrupts, timers, DMA) at
// the PS1's frame rate, and shows the GPU's display (#86, ADR 0013). The user's disc dump, if
// there is one, goes in the CD-ROM drive (#87, ADR 0014). The SPU's samples go to phal audio
// (#90, ADR 0017). It reaches the device only through phal_api.
#include "disc/boot.h"
#include "disc/cue.h"
#include "disc/disc.h"
#include "hw/video.h"
#include "input.h"
#include "rt_plugin.h"
#include "system.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <dlfcn.h>

namespace {

using anqa::ps1::BootExe;
using anqa::ps1::Disc;
using anqa::ps1::kBiosBytes;
using anqa::ps1::Source;
using anqa::ps1::MemoryCard;
using anqa::ps1::System;

// The user's BIOS dump, at the top of the imports root. For now the user copies it there
// under this name; the launcher's BIOS import (Phase 3) will name it.
constexpr const char kBiosPath[] = "ps1-bios.bin";
// The user's disc dump: its CUE sheet under this name, its BIN files beside it under the names
// it gives. The launcher's game import (Phase 3) will put them there.
constexpr const char kDiscPath[] = "ps1-disc.cue";
// Slot 1's memory card, at the top of the saves root: the card's bytes, nothing else (ADR 0016).
constexpr const char kCardPath[] = "memcard1.mcd";
// A PS1 frame in nanoseconds: 263 scanlines of 3413 cycles of the NTSC video clock.
constexpr double kFrameNs = 1e9 * anqa::ps1::kLines * anqa::ps1::kVideoPerLine / 53693175.0;
constexpr double kCpuHz = 33868800.0;  // the CPU clock, 44100 Hz * 768
constexpr double kFrameCycles = kFrameNs * kCpuHz / 1e9;
constexpr double kMaxDue = 2 * kFrameCycles;  // a host frame that far behind drops the rest
constexpr uint32_t kAudioRate = 44100;           // the SPU's
constexpr uint32_t kMaxQueued = kAudioRate / 10;  // more than 100 ms queued: the frame's samples are dropped

const phal_api* host;
std::unique_ptr<System> ps1;
bool started;    // whether last_ns is set
double last_ns;  // the host clock at the last host frame
double due;      // PS1 cycles owed, the fraction carried over
std::optional<BootExe> boot_exe;  // the disc's, until the CPU is seen running it
phal_file* card_file;  // nullptr: the card lives in memory only, or there is none
bool card_failed;      // a write to card_file failed (logged once)
bool audio_on;         // audio_open succeeded
std::vector<float> audio_buf;
uint64_t audio_frames;  // queued since load, for the shutdown summary

void log_bus(void*, const char* message) { phal_logf(host, PHAL_LOG_WARN, "ps1 %s", message); }
void log_info(void*, const char* message) { phal_logf(host, PHAL_LOG_INFO, "ps1 %s", message); }

// The display's way to the screen (ADR 0013): each frame the GPU's display area goes as RGBA8
// into a host-visible staging buffer, and one command buffer copies it into the frame image
// and leaves that as phal.h asks.
constexpr uint32_t kMaxWidth = 640, kMaxHeight = 480;
constexpr VkDeviceSize kStagingBytes = VkDeviceSize{kMaxWidth} * kMaxHeight * 4;

struct Screen {
    PFN_vkDestroyCommandPool DestroyCommandPool = nullptr;
    PFN_vkBeginCommandBuffer BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer EndCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage = nullptr;
    PFN_vkDestroyBuffer DestroyBuffer = nullptr;
    PFN_vkFreeMemory FreeMemory = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t* mapped = nullptr;
    uint32_t width = 0, height = 0;  // the frame image's size, as last configured
} screen;

void screen_destroy() {
    if (screen.pool) screen.DestroyCommandPool(screen.dev, screen.pool, nullptr);  // frees screen.cmd
    if (screen.staging) screen.DestroyBuffer(screen.dev, screen.staging, nullptr);
    if (screen.memory) screen.FreeMemory(screen.dev, screen.memory, nullptr);  // unmaps it
    screen = Screen{};
}

int screen_create(const phal_vulkan& pv) {
    const auto gipa = pv.get_instance_proc_addr;
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(pv.instance, "vkGetDeviceProcAddr"));
    auto memory_properties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        gipa(pv.instance, "vkGetPhysicalDeviceMemoryProperties"));
    if (!gdpa || !memory_properties) return PHAL_ERR_UNSUPPORTED;
    const auto get = [&](const char* name) { return gdpa(pv.device, name); };
    auto create_pool = reinterpret_cast<PFN_vkCreateCommandPool>(get("vkCreateCommandPool"));
    auto allocate = reinterpret_cast<PFN_vkAllocateCommandBuffers>(get("vkAllocateCommandBuffers"));
    auto create_buffer = reinterpret_cast<PFN_vkCreateBuffer>(get("vkCreateBuffer"));
    auto requirements = reinterpret_cast<PFN_vkGetBufferMemoryRequirements>(get("vkGetBufferMemoryRequirements"));
    auto allocate_memory = reinterpret_cast<PFN_vkAllocateMemory>(get("vkAllocateMemory"));
    auto bind = reinterpret_cast<PFN_vkBindBufferMemory>(get("vkBindBufferMemory"));
    auto map = reinterpret_cast<PFN_vkMapMemory>(get("vkMapMemory"));
    screen.DestroyCommandPool = reinterpret_cast<PFN_vkDestroyCommandPool>(get("vkDestroyCommandPool"));
    screen.BeginCommandBuffer = reinterpret_cast<PFN_vkBeginCommandBuffer>(get("vkBeginCommandBuffer"));
    screen.EndCommandBuffer = reinterpret_cast<PFN_vkEndCommandBuffer>(get("vkEndCommandBuffer"));
    screen.CmdPipelineBarrier = reinterpret_cast<PFN_vkCmdPipelineBarrier>(get("vkCmdPipelineBarrier"));
    screen.CmdCopyBufferToImage = reinterpret_cast<PFN_vkCmdCopyBufferToImage>(get("vkCmdCopyBufferToImage"));
    screen.DestroyBuffer = reinterpret_cast<PFN_vkDestroyBuffer>(get("vkDestroyBuffer"));
    screen.FreeMemory = reinterpret_cast<PFN_vkFreeMemory>(get("vkFreeMemory"));
    if (!create_pool || !allocate || !create_buffer || !requirements || !allocate_memory || !bind || !map ||
        !screen.DestroyCommandPool || !screen.BeginCommandBuffer || !screen.EndCommandBuffer ||
        !screen.CmdPipelineBarrier || !screen.CmdCopyBufferToImage || !screen.DestroyBuffer || !screen.FreeMemory) {
        screen = Screen{};
        return PHAL_ERR_UNSUPPORTED;
    }
    screen.dev = pv.device;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = pv.queue_family;
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = kStagingBytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (create_pool(screen.dev, &pci, nullptr, &screen.pool) != VK_SUCCESS ||
        (cai.commandPool = screen.pool, allocate(screen.dev, &cai, &screen.cmd)) != VK_SUCCESS ||
        create_buffer(screen.dev, &bci, nullptr, &screen.staging) != VK_SUCCESS) {
        screen_destroy();
        return PHAL_ERR_NO_MEMORY;
    }
    // Host-visible and coherent: the CPU's writes reach the GPU at the next submit.
    VkMemoryRequirements req{};
    requirements(screen.dev, screen.staging, &req);
    VkPhysicalDeviceMemoryProperties props{};
    memory_properties(pv.physical_device, &props);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = props.memoryTypeCount;
    for (uint32_t i = 0; i < props.memoryTypeCount && type == props.memoryTypeCount; ++i) {
        if ((req.memoryTypeBits >> i & 1) && (props.memoryTypes[i].propertyFlags & want) == want) type = i;
    }
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    void* mapped = nullptr;
    if (type == props.memoryTypeCount || allocate_memory(screen.dev, &mai, nullptr, &screen.memory) != VK_SUCCESS ||
        bind(screen.dev, screen.staging, screen.memory, 0) != VK_SUCCESS ||
        map(screen.dev, screen.memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) {
        screen_destroy();
        return PHAL_ERR_NO_MEMORY;
    }
    screen.mapped = static_cast<uint8_t*>(mapped);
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

// Sizes the frame image to the display; called between frames.
int screen_configure(uint32_t width, uint32_t height) {
    if (width == screen.width && height == screen.height) return PHAL_OK;
    const int r = host->video_configure(width, height);
    if (r == PHAL_OK) screen.width = width, screen.height = height;
    return r;
}

// Fills the staging buffer with the display, records its copy into the begun frame and ends
// it: end_frame's result, or PHAL_ERR_NO_MEMORY if Vulkan fails first. The staging buffer is
// free to write: the last end_frame waited for the GPU.
int screen_frame(const phal_frame& frame) {
    if (frame.width != screen.width || frame.height != screen.height) return PHAL_ERR_STATE;
    ps1->gpu().display_rgba(screen.mapped);
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (screen.BeginCommandBuffer(screen.cmd, &begin) != VK_SUCCESS) return PHAL_ERR_NO_MEMORY;
    const VkImageMemoryBarrier to_dst = barrier(frame.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                0, VK_ACCESS_TRANSFER_WRITE_BIT);
    screen.CmdPipelineBarrier(screen.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                              0, nullptr, 1, &to_dst);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {frame.width, frame.height, 1};
    screen.CmdCopyBufferToImage(screen.cmd, screen.staging, frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    const VkImageMemoryBarrier to_src =
        barrier(frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    screen.CmdPipelineBarrier(screen.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                              nullptr, 1, &to_src);
    if (screen.EndCommandBuffer(screen.cmd) != VK_SUCCESS) return PHAL_ERR_NO_MEMORY;
    return host->video_end_frame(&screen.cmd, 1);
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
    } else if (ps1->load_bios(image, &err)) {
        phal_logf(host, PHAL_LOG_INFO, "ps1: BIOS loaded from %s", kBiosPath);
        return PHAL_OK;
    }
    phal_logf(host, PHAL_LOG_ERROR, "ps1: %s: %s", kBiosPath, err.c_str());
    return PHAL_ERR_INVALID;
}

// A BIN file in the imports root.
class PhalSource : public Source {
public:
    PhalSource(phal_file* f, uint64_t size) : f_(f), size_(size) {}
    ~PhalSource() override { host->file_close(f_); }
    uint64_t size() const override { return size_; }
    bool read(uint64_t offset, void* buf, size_t size) override {
        return host->file_read_at(f_, offset, buf, size) == static_cast<int64_t>(size);
    }

private:
    phal_file* f_;
    uint64_t size_;
};

// `code`, if given, gets the phal error when the file doesn't open.
std::unique_ptr<Source> open_bin(const std::string& name, std::string* err, int64_t* code = nullptr) {
    phal_file* f = nullptr;
    const int r = host->file_open(PHAL_ROOT_IMPORTS, name.c_str(), PHAL_OPEN_READ, &f);
    const int64_t size = r == PHAL_OK ? host->file_size(f) : r;
    if (size < 0) {
        if (r == PHAL_OK) host->file_close(f);
        *err = name + ": can't open (error " + std::to_string(size) + ")";
        if (code) *code = size;
        return nullptr;
    }
    return std::make_unique<PhalSource>(f, static_cast<uint64_t>(size));
}

// Puts the user's disc in the drive, if there is one; without it the BIOS finds no disc.
// Logs why a disc can't be used, and fails then.
int load_disc() {
    std::string err;
    int64_t code = PHAL_OK;
    auto cue_file = open_bin(kDiscPath, &err, &code);
    if (code == PHAL_ERR_NOT_FOUND) {
        phal_logf(host, PHAL_LOG_INFO, "ps1: no disc (a dump's CUE sheet goes in imports as %s)", kDiscPath);
        return PHAL_OK;
    }
    std::unique_ptr<Disc> disc;
    if (!cue_file) {
        err = err.substr(err.find(": ") + 2);  // "can't open (error N)": the name is logged below
    } else {
        std::string text(static_cast<size_t>(std::min<uint64_t>(cue_file->size(), 64 * 1024 + 1)), '\0');
        if (!cue_file->read(0, text.data(), text.size())) {
            err = "can't read it";
        } else if (const auto cue = anqa::ps1::parse_cue(text, &err)) {
            disc = Disc::open(*cue, [](const std::string& name, std::string* e) { return open_bin(name, e); }, &err);
        }
    }
    if (!disc) {
        phal_logf(host, PHAL_LOG_ERROR, "ps1: %s: %s", kDiscPath, err.c_str());
        return PHAL_ERR_INVALID;
    }
    boot_exe = anqa::ps1::find_boot_exe(*disc, &err);
    if (boot_exe) {
        phal_logf(host, PHAL_LOG_INFO, "ps1: disc %s: %zu tracks, boots %s", kDiscPath, disc->tracks().size(),
                  boot_exe->cnf.boot.c_str());
    } else {
        phal_logf(host, PHAL_LOG_INFO, "ps1: disc %s: %zu tracks, no boot EXE (%s)", kDiscPath, disc->tracks().size(),
                  err.c_str());
    }
    ps1->insert_disc(std::move(disc));
    return PHAL_OK;
}

// Logs once when the CPU is seen running the disc's boot EXE (checked each host frame).
void watch_boot() {
    if (!boot_exe) return;
    const uint32_t pc = ps1->cpu().state().pc;
    const auto word = [](uint32_t addr) {
        uint32_t v = 0;
        ps1->bus().read32(addr, &v);
        return v;
    };
    if (!anqa::ps1::runs_exe(*boot_exe, pc, word)) return;
    phal_logf(host, PHAL_LOG_INFO, "ps1: boot EXE %s running at frame %llu, pc 0x%08x", boot_exe->cnf.boot.c_str(),
              static_cast<unsigned long long>(ps1->frames()), pc);
    boot_exe.reset();
}

// Opens slot 1's card file, creating a formatted card if there is none. A file of any other
// size is never touched: the slot is left empty instead. Without a saves root the card lives
// in memory only.
void load_card() {
    MemoryCard& card = ps1->card();
    int r = host->file_open(PHAL_ROOT_SAVES, kCardPath, PHAL_OPEN_READ | PHAL_OPEN_WRITE, &card_file);
    if (r != PHAL_OK) {
        card_file = nullptr;
        phal_logf(host, PHAL_LOG_WARN, "ps1: can't open %s in the saves root (error %d): the memory card won't be kept",
                  kCardPath, r);
        return;
    }
    const int64_t size = host->file_size(card_file);
    if (size < 0) {
        r = static_cast<int>(size);
    } else if (size == 0) {  // new: written whole now
        r = host->file_write_at(card_file, 0, card.data().data(), MemoryCard::kBytes) == MemoryCard::kBytes ? PHAL_OK
                                                                                                         : PHAL_ERR_IO;
        if (r == PHAL_OK) {
            phal_logf(host, PHAL_LOG_INFO, "ps1: memory card %s created", kCardPath);
            return;
        }
        // A part-written file would be refused for its size on every later start: remove it.
        host->file_close(card_file);
        card_file = nullptr;
        host->file_remove(PHAL_ROOT_SAVES, kCardPath);
        phal_logf(host, PHAL_LOG_ERROR, "ps1: can't create %s: slot 1 is empty", kCardPath);
        ps1->sio().connect(0, &ps1->pad(), nullptr);
        return;
    } else if (size == MemoryCard::kBytes) {
        r = host->file_read_at(card_file, 0, card.data().data(), MemoryCard::kBytes) == MemoryCard::kBytes ? PHAL_OK
                                                                                                        : PHAL_ERR_IO;
        if (r == PHAL_OK) {
            phal_logf(host, PHAL_LOG_INFO, "ps1: memory card %s loaded", kCardPath);
            return;
        }
    }
    if (r == PHAL_OK) {
        phal_logf(host, PHAL_LOG_ERROR, "ps1: %s is %lld bytes, not %u: left alone, slot 1 is empty", kCardPath,
                  static_cast<long long>(size), MemoryCard::kBytes);
    } else {
        phal_logf(host, PHAL_LOG_ERROR, "ps1: can't read %s (error %d): slot 1 is empty", kCardPath, r);
    }
    host->file_close(card_file);
    card_file = nullptr;
    ps1->sio().connect(0, &ps1->pad(), nullptr);
}

// Writes the sectors the game wrote since the last call. A failed write stays dirty and is
// tried again next time.
void save_card() {
    MemoryCard& card = ps1->card();
    if (!card.dirty().any()) return;
    if (!card_file) {
        card.dirty().reset();
        return;
    }
    for (uint32_t s = 0; s < MemoryCard::kSectors; ++s) {
        if (!card.dirty()[s]) continue;
        const uint64_t at = uint64_t{s} * MemoryCard::kSectorBytes;
        const int64_t n = host->file_write_at(card_file, at, card.data().data() + at, MemoryCard::kSectorBytes);
        if (n == MemoryCard::kSectorBytes) {
            card.dirty().reset(s);
        } else if (!card_failed) {
            card_failed = true;
            phal_logf(host, PHAL_LOG_ERROR, "ps1: can't write %s (result %lld): retrying", kCardPath,
                      static_cast<long long>(n));
        }
    }
}

// Opens stereo output at the SPU's rate; without it the game runs silent.
void open_audio() {
    const int r = host->audio_open(kAudioRate, 2);
    audio_on = r == PHAL_OK;
    if (!audio_on) phal_logf(host, PHAL_LOG_INFO, "ps1: no audio output (error %d): running silent", r);
}

// Queues the samples the SPU made this host frame, unless enough are queued already.
void play_audio() {
    std::vector<int16_t>& samples = ps1->spu().output();
    if (audio_on && !samples.empty() && host->audio_queued_frames() < kMaxQueued) {
        audio_buf.resize(samples.size());
        for (size_t i = 0; i < samples.size(); ++i) audio_buf[i] = samples[i] / 32768.0f;
        const int r = host->audio_queue(audio_buf.data(), static_cast<uint32_t>(samples.size() / 2));
        if (r == PHAL_OK) audio_frames += samples.size() / 2;
        if (r != PHAL_OK) {
            phal_logf(host, PHAL_LOG_ERROR, "ps1: audio_queue failed (error %d): running silent", r);
            host->audio_close();
            audio_on = false;
        }
    }
    samples.clear();
}

// Every connected host pad drives port 1's pad.
void read_pads() {
    uint16_t buttons = 0;
    for (uint32_t i = 0; i < PHAL_MAX_PADS; ++i) {
        phal_pad p{};
        p.size = sizeof p;
        if (host->input_pad(i, &p) == PHAL_OK) buttons |= anqa::ps1::pad_buttons(p);
    }
    ps1->pad().set_buttons(buttons);
}

int p_init(const phal_api* api) {
    host = api;
    return PHAL_OK;
}

// The game module (#91): a recompiled EXE, from any path the host gives. Closed only once the
// System that runs it is gone.
void* module_handle;

void close_module() {
    if (module_handle) dlclose(module_handle);
    module_handle = nullptr;
}

// None: the interpreter runs everything. One that can't be used fails the load: running the
// game interpreted instead would hide a broken pack.
int load_module(const char* path) {
    if (!path || !*path) return PHAL_OK;
    std::string err;
    module_handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    const auto fn = module_handle ? reinterpret_cast<ps1_module_fn>(dlsym(module_handle, PS1_MODULE_SYMBOL)) : nullptr;
    if (!fn) {
        const char* e = dlerror();
        err = e ? e : "no " PS1_MODULE_SYMBOL;
    } else if (const ps1_module* m = fn(); ps1->use_module(m, &err)) {
        phal_logf(host, PHAL_LOG_INFO, "ps1: game module %s: %u functions", path, m->func_count);
        return PHAL_OK;
    }
    phal_logf(host, PHAL_LOG_ERROR, "ps1: game module %s: %s", path, err.c_str());
    return PHAL_ERR_INVALID;
}

int p_load(const rt_manifest* manifest, const char* module_path) {
    (void)manifest;
    ps1 = std::make_unique<System>(log_bus, nullptr, log_info);  // the CPU at the BIOS's first instruction
    close_module();  // the last load's, its System gone
    boot_exe.reset();
    int r = load_module(module_path);
    if (r == PHAL_OK) r = load_bios();
    if (r == PHAL_OK) r = load_disc();
    if (r != PHAL_OK) return r;
    card_failed = false;
    load_card();
    audio_frames = 0;
    open_audio();
    started = false;
    due = kFrameCycles / 2;  // the first host frame runs half a PS1 frame, a 120 Hz frame's worth
    const phal_vulkan* pv = host->video_vulkan();
    if (!pv) return PHAL_ERR_STATE;
    r = screen_create(*pv);
    if (r == PHAL_OK) r = screen_configure(ps1->gpu().display_width(), ps1->gpu().display_height());
    return r;  // shutdown frees what was made
}

// Each host frame runs the PS1 cycles due since the last one by the host clock, so a 120 Hz
// screen runs about half a PS1 frame each time instead of a whole one every second frame.
// When the host falls behind, at most kMaxDue cycles run and the rest are dropped.
void run_due_cycles() {
    const double now = static_cast<double>(host->time_ns());
    if (started) due += (now - last_ns) * kCpuHz / 1e9;
    started = true;
    last_ns = now;
    due = std::min(due, kMaxDue);
    const auto cycles = static_cast<uint64_t>(due);
    ps1->run(cycles);
    due -= static_cast<double>(cycles);
}

int p_run_frame() {
    read_pads();
    run_due_cycles();
    play_audio();
    watch_boot();
    save_card();
    int r = screen_configure(ps1->gpu().display_width(), ps1->gpu().display_height());
    phal_frame frame{};
    frame.size = sizeof frame;
    if (r == PHAL_OK) r = host->video_begin_frame(&frame);
    if (r == PHAL_OK) r = screen_frame(frame);
    return r == PHAL_OK ? RT_FRAME_CONTINUE : r;
}

int p_save_state(void*, size_t*) { return PHAL_ERR_UNSUPPORTED; }
int p_load_state(const void*, size_t) { return PHAL_ERR_UNSUPPORTED; }

void p_shutdown() {
    screen_destroy();  // every end_frame waited for the GPU
    if (audio_on) host->audio_close();
    audio_on = false;
    if (card_file) {
        save_card();
        host->file_close(card_file);
        card_file = nullptr;
    }
    if (ps1) {
        auto& cpu = ps1->cpu();
        phal_logf(host, PHAL_LOG_INFO,
                  "ps1: %llu frames, CPU ran %llu instructions and %llu exceptions, ending at pc 0x%08x, "
                  "GPU got %llu GP0 words and %llu GP1 commands",
                  static_cast<unsigned long long>(ps1->frames()), static_cast<unsigned long long>(cpu.instructions()),
                  static_cast<unsigned long long>(cpu.exceptions()), cpu.state().pc,
                  static_cast<unsigned long long>(ps1->gpu().gp0_words()),
                  static_cast<unsigned long long>(ps1->gpu().gp1_commands()));
        phal_logf(host, PHAL_LOG_INFO, "ps1: %llu audio frames queued", static_cast<unsigned long long>(audio_frames));
        if (const anqa::ps1::Recompiled* code = ps1->recompiled()) {
            phal_logf(host, PHAL_LOG_INFO, "ps1: recompiled code ran %llu of them",
                      static_cast<unsigned long long>(code->recompiled_cycles()));
        }
    }
    ps1.reset();
    close_module();
    boot_exe.reset();
    host = nullptr;
}

const rt_plugin kPlugin = {
    PHAL_ABI_VERSION, static_cast<uint32_t>(sizeof(rt_plugin)), "ps1",
    p_init, p_load, p_run_frame, p_save_state, p_load_state, p_shutdown,
};

}  // namespace

RT_EXPORT const rt_plugin* rt_get_plugin(void) { return &kPlugin; }
