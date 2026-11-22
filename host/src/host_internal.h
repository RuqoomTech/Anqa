// Host functions shared between the files in host/src. Not part of any public interface:
// plugins only see phal.h through the table from anqa_host_api().
#pragma once

#include "phal.h"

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

int fiber_from_thread(phal_fiber** out);
int fiber_create(size_t stack_size, phal_fiber_fn fn, void* user, phal_fiber** out);
void fiber_switch(phal_fiber* to);
phal_fiber* fiber_current();
void fiber_destroy(phal_fiber* f);

}  // namespace anqa
