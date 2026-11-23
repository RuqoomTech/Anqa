// The phal_api table. Each group starts as a placeholder and is replaced by the task that
// builds it: audio #36, input #37.
// Done: time and logging (time_log.cpp), files (files.cpp), threads (threads.cpp), fibers
// (fiber.cpp; x86-64 and AArch64), video (video.cpp; headless).
#include "anqa_host.h"
#include "host_internal.h"

namespace {

constexpr int kUnsupported = PHAL_ERR_UNSUPPORTED;

template <class T>
int unsupported_sized(T* out) {
    anqa::clear_sized(out);
    return kUnsupported;
}

int audio_open_placeholder(uint32_t, uint32_t) { return kUnsupported; }
int audio_queue_placeholder(const float*, uint32_t) { return kUnsupported; }
uint32_t audio_queued_frames_placeholder() { return 0; }
void audio_close_placeholder() {}

int input_pad_placeholder(uint32_t, phal_pad* out) { return unsupported_sized(out); }

// Designated initializers must follow the struct order, so a misplaced entry fails to compile.
constexpr phal_api kApi = {
    .abi_version = PHAL_ABI_VERSION,
    .size = sizeof(phal_api),
    .log = anqa::log,
    .time_ns = anqa::time_ns,
    .sleep_ns = anqa::sleep_ns,
    .file_open = anqa::file_open,
    .file_read_at = anqa::file_read_at,
    .file_write_at = anqa::file_write_at,
    .file_size = anqa::file_size,
    .file_close = anqa::file_close,
    .file_remove = anqa::file_remove,
    .dir_create = anqa::dir_create,
    .dir_list = anqa::dir_list,
    .thread_create = anqa::thread_create,
    .thread_join = anqa::thread_join,
    .thread_pin_current = anqa::thread_pin_current,
    .cpu_count = anqa::cpu_count,
    .fiber_from_thread = anqa::fiber_from_thread,
    .fiber_create = anqa::fiber_create,
    .fiber_switch = anqa::fiber_switch,
    .fiber_current = anqa::fiber_current,
    .fiber_destroy = anqa::fiber_destroy,
    .video_vulkan = anqa::video_vulkan,
    .video_configure = anqa::video_configure,
    .video_begin_frame = anqa::video_begin_frame,
    .video_end_frame = anqa::video_end_frame,
    .video_queue_submit = anqa::video_queue_submit,
    .audio_open = audio_open_placeholder,
    .audio_queue = audio_queue_placeholder,
    .audio_queued_frames = audio_queued_frames_placeholder,
    .audio_close = audio_close_placeholder,
    .input_pad = input_pad_placeholder,
};

}  // namespace

extern "C" const phal_api* anqa_host_api(void) { return &kApi; }
