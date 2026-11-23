// Host functions shared between the files in host/src. Not part of any public interface:
// plugins only see phal.h through the table from anqa_host_api().
#pragma once

#include "phal.h"

#include <sched.h>

namespace anqa {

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

}  // namespace anqa
