// Host functions shared between the files in host/src. Not part of any public interface:
// plugins only see phal.h through the table from anqa_host_api().
#pragma once

#include "phal.h"

namespace anqa {

void log(int32_t level, const char* message);
uint64_t time_ns();
void sleep_ns(uint64_t ns);

}  // namespace anqa
