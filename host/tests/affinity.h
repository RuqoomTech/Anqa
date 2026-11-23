// CPU-affinity helpers for the thread and pool tests.
#pragma once

#include <cstdio>
#include <string>

#include <sched.h>

inline std::string cpus(const cpu_set_t& set) {  // "0,1,6" for messages and comparisons
    std::string s;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (!CPU_ISSET(cpu, &set)) continue;
        if (!s.empty()) s += ',';
        s += std::to_string(cpu);
    }
    return s;
}

inline cpu_set_t current_affinity() {
    cpu_set_t s;
    CPU_ZERO(&s);
    sched_getaffinity(0, sizeof s, &s);
    return s;
}

// Pinned to class `cls`: inside it, and covering every CPU of it in `start` (what the test could
// use at start; the kernel trims a pin to the process's cpuset). If `start` holds none of the
// class, the pin may instead have failed and left `creator`'s cores.
inline bool pinned_to(const cpu_set_t& now, const cpu_set_t& cls, const cpu_set_t& start,
                      const cpu_set_t& creator) {
    cpu_set_t inside, usable, covered;
    CPU_AND(&inside, &now, &cls);
    CPU_AND(&usable, &cls, &start);
    CPU_AND(&covered, &usable, &now);
    if (CPU_COUNT(&now) > 0 && CPU_EQUAL(&inside, &now) && CPU_EQUAL(&covered, &usable)) return true;
    if (CPU_COUNT(&usable) == 0 && CPU_EQUAL(&now, &creator)) return true;
    std::fprintf(stderr, "affinity %s is not a pin to %s (usable at start: %s)\n", cpus(now).c_str(),
                 cpus(cls).c_str(), cpus(usable).c_str());
    return false;
}
