// Host functions shared between the files in host/src. Not part of any public interface:
// plugins only see phal.h through the table from anqa_host_api().
#pragma once

#include "phal.h"

union SDL_Event;

#include <sched.h>

#include <algorithm>
#include <cstring>

namespace anqa {

// Sized output structs (phal.h): the bytes after `size`, never past the caller's version.
// Zeroes them.
template <class T>
void clear_sized(T* out) {
    if (out && out->size > sizeof out->size) {
        const std::size_t n = std::min<std::size_t>(out->size, sizeof(T));
        std::memset(reinterpret_cast<char*>(out) + sizeof out->size, 0, n - sizeof out->size);
    }
}
// Copies them from `from`, keeping out->size.
template <class T>
void fill_sized(T* out, const T& from) {
    if (out->size > sizeof out->size) {
        const std::size_t n = std::min<std::size_t>(out->size, sizeof(T));
        std::memcpy(reinterpret_cast<char*>(out) + sizeof out->size,
                    reinterpret_cast<const char*>(&from) + sizeof out->size, n - sizeof out->size);
    }
}

void log(int32_t level, const char* message);
uint64_t time_ns();
void sleep_ns(uint64_t ns);

int file_open(int32_t root, const char* path, uint32_t flags, phal_file** out);
int64_t file_read_at(phal_file* f, uint64_t offset, void* buf, uint64_t size);
int64_t file_write_at(phal_file* f, uint64_t offset, const void* buf, uint64_t size);
int64_t file_size(phal_file* f);
void file_close(phal_file* f);
int file_remove(int32_t root, const char* path);
int dir_create(int32_t root, const char* path);
int dir_list(int32_t root, const char* path, phal_dir_fn fn, void* user);

// A deflated zip entry, readable at any offset (zip_entry.cpp, ADR 0020): `packed` bytes of raw
// deflate at `offset` in fd, `size` bytes inflated. It doesn't own fd. Thread-safe.
struct Inflater;
// PHAL_OK, PHAL_ERR_NO_MEMORY, or PHAL_ERR_UNSUPPORTED in a build without zlib.
int inflater_new(int fd, uint64_t offset, uint64_t packed, uint64_t size, Inflater** out);
// Bytes read (fewer only at the entry's end), or PHAL_ERR_IO for a read error or bad data.
int64_t inflater_read(Inflater* z, uint64_t offset, void* buf, uint64_t size);
void inflater_free(Inflater* z);

int thread_create(phal_thread_fn fn, void* user, const char* name, int32_t core, phal_thread** out);
int thread_join(phal_thread* t);
int thread_pin_current(int32_t core);
uint32_t cpu_count(int32_t core);

// The CPUs of each PHAL_CORE_* class. `all` is every online CPU; big and little are never
// empty.
struct CoreSets {
    cpu_set_t all;
    cpu_set_t big;
    cpu_set_t little;
};
// Parses a sysfs CPU list such as "0-3,6-7\n". False on anything else.
bool parse_cpu_list(const char* text, cpu_set_t* out);
// Classes the online CPUs from a sysfs cpu directory (/sys/devices/system/cpu, or a test
// fixture): its `online` list and each cpuN/cpufreq/cpuinfo_max_freq. `fallback` stands in for
// an unreadable online list.
CoreSets classify_cores(const char* cpu_dir, const cpu_set_t& fallback);
const CoreSets& core_sets();  // this device's, read once
int pin_current_to(const cpu_set_t& set);  // 0, or -errno

int fiber_from_thread(phal_fiber** out);
int fiber_create(size_t stack_size, phal_fiber_fn fn, void* user, phal_fiber** out);
void fiber_switch(phal_fiber* to);
phal_fiber* fiber_current();
void fiber_destroy(phal_fiber* f);

const phal_vulkan* video_vulkan();
int video_configure(uint32_t width, uint32_t height);
int video_begin_frame(phal_frame* out);
int video_end_frame(const VkCommandBuffer* cmds, uint32_t count);
int video_queue_submit(const VkSubmitInfo* submits, uint32_t count, VkFence fence);

int audio_open(uint32_t sample_rate, uint32_t channels);
int audio_queue(const float* samples, uint32_t frames);
uint32_t audio_queued_frames();
void audio_close();

int input_pad(uint32_t index, phal_pad* out);
bool input_started();
void input_event(const SDL_Event& e);  // from anqa_host_pump
void input_snapshot();                 // what input_pad reads until the next pump

bool video_windowed();                 // a window is open
void video_event(const SDL_Event& e);  // from anqa_host_pump
void pump_reset();                     // a new run: forget an earlier quit request

}  // namespace anqa
