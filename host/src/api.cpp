// The phal_api table. Each group starts as a placeholder and is replaced by the task that
// builds it: time and logging #26, files #27, fibers #28/#29, threads #31, video #34,
// audio #36, input #37.
#include "anqa_host.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr int kUnsupported = PHAL_ERR_UNSUPPORTED;

template <class T>
int unsupported_out(T** out) {
    if (out) *out = nullptr;
    return kUnsupported;
}

// Zeroes a sized output struct after its size field, up to the bytes the caller's version has.
template <class T>
int unsupported_sized(T* out) {
    if (out && out->size > sizeof out->size) {
        const std::size_t n = std::min<std::size_t>(out->size, sizeof(T));
        std::memset(reinterpret_cast<char*>(out) + sizeof out->size, 0, n - sizeof out->size);
    }
    return kUnsupported;
}

void log_placeholder(int32_t, const char*) {}
uint64_t time_ns_placeholder() { return 0; }
void sleep_ns_placeholder(uint64_t) {}

int file_open_placeholder(int32_t, const char*, uint32_t, phal_file** out) { return unsupported_out(out); }
int64_t file_read_at_placeholder(phal_file*, uint64_t, void*, uint64_t) { return kUnsupported; }
int64_t file_write_at_placeholder(phal_file*, uint64_t, const void*, uint64_t) { return kUnsupported; }
int64_t file_size_placeholder(phal_file*) { return kUnsupported; }
void file_close_placeholder(phal_file*) {}
int file_remove_placeholder(int32_t, const char*) { return kUnsupported; }
int dir_create_placeholder(int32_t, const char*) { return kUnsupported; }
int dir_list_placeholder(int32_t, const char*, phal_dir_fn, void*) { return kUnsupported; }

int thread_create_placeholder(phal_thread_fn, void*, const char*, int32_t, phal_thread** out) { return unsupported_out(out); }
int thread_join_placeholder(phal_thread*) { return kUnsupported; }
int thread_pin_current_placeholder(int32_t) { return kUnsupported; }
uint32_t cpu_count_placeholder(int32_t) { return 0; }

int fiber_from_thread_placeholder(phal_fiber** out) { return unsupported_out(out); }
int fiber_create_placeholder(size_t, phal_fiber_fn, void*, phal_fiber** out) { return unsupported_out(out); }
void fiber_switch_placeholder(phal_fiber*) {}
phal_fiber* fiber_current_placeholder() { return nullptr; }
void fiber_destroy_placeholder(phal_fiber*) {}

const phal_vulkan* video_vulkan_placeholder() { return nullptr; }
int video_configure_placeholder(uint32_t, uint32_t) { return kUnsupported; }
int video_begin_frame_placeholder(phal_frame* out) { return unsupported_sized(out); }
int video_end_frame_placeholder(const VkCommandBuffer*, uint32_t) { return kUnsupported; }
int video_queue_submit_placeholder(const VkSubmitInfo*, uint32_t, VkFence) { return kUnsupported; }

int audio_open_placeholder(uint32_t, uint32_t) { return kUnsupported; }
int audio_queue_placeholder(const float*, uint32_t) { return kUnsupported; }
uint32_t audio_queued_frames_placeholder() { return 0; }
void audio_close_placeholder() {}

int input_pad_placeholder(uint32_t, phal_pad* out) { return unsupported_sized(out); }

// Designated initializers must follow the struct order, so a misplaced entry fails to compile.
constexpr phal_api kApi = {
    .abi_version = PHAL_ABI_VERSION,
    .size = sizeof(phal_api),
    .log = log_placeholder,
    .time_ns = time_ns_placeholder,
    .sleep_ns = sleep_ns_placeholder,
    .file_open = file_open_placeholder,
    .file_read_at = file_read_at_placeholder,
    .file_write_at = file_write_at_placeholder,
    .file_size = file_size_placeholder,
    .file_close = file_close_placeholder,
    .file_remove = file_remove_placeholder,
    .dir_create = dir_create_placeholder,
    .dir_list = dir_list_placeholder,
    .thread_create = thread_create_placeholder,
    .thread_join = thread_join_placeholder,
    .thread_pin_current = thread_pin_current_placeholder,
    .cpu_count = cpu_count_placeholder,
    .fiber_from_thread = fiber_from_thread_placeholder,
    .fiber_create = fiber_create_placeholder,
    .fiber_switch = fiber_switch_placeholder,
    .fiber_current = fiber_current_placeholder,
    .fiber_destroy = fiber_destroy_placeholder,
    .video_vulkan = video_vulkan_placeholder,
    .video_configure = video_configure_placeholder,
    .video_begin_frame = video_begin_frame_placeholder,
    .video_end_frame = video_end_frame_placeholder,
    .video_queue_submit = video_queue_submit_placeholder,
    .audio_open = audio_open_placeholder,
    .audio_queue = audio_queue_placeholder,
    .audio_queued_frames = audio_queued_frames_placeholder,
    .audio_close = audio_close_placeholder,
    .input_pad = input_pad_placeholder,
};

}  // namespace

extern "C" const phal_api* anqa_host_api(void) { return &kApi; }
