// phal threads: pthreads, each pinned to a core class with sched_setaffinity. Core classes come
// once from sysfs (classify_cores): LITTLE is the slowest group of online cores by
// cpuinfo_max_freq, BIG every faster core.
#include "host_internal.h"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

#include <pthread.h>

struct phal_thread {
    pthread_t handle;
    phal_thread_fn fn;
    void* user;
    int32_t core;
    char name[16];  // the 15-byte limit of pthread_setname_np on Linux and Android
};

namespace anqa {
namespace {

constexpr int kMaxCpus = CPU_SETSIZE;

bool valid_core(int32_t core) {
    return core == PHAL_CORE_ANY || core == PHAL_CORE_BIG || core == PHAL_CORE_LITTLE;
}

// Reads a small sysfs file into `out` (NUL-terminated). False if missing or too long.
bool read_small(const std::string& path, char* out, std::size_t cap) {
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    const std::size_t n = std::fread(out, 1, cap - 1, f);
    const bool more = std::fgetc(f) != EOF;
    std::fclose(f);
    out[n] = '\0';
    return !more;
}

// A decimal number at *p, at most `max`. Advances p past it.
bool parse_number(const char*& p, unsigned long max, unsigned long* out) {
    if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long v = std::strtoul(p, &end, 10);
    if (errno != 0 || v > max) return false;
    p = end;
    *out = v;
    return true;
}

bool only_space(const char* p) {
    while (std::isspace(static_cast<unsigned char>(*p))) ++p;
    return *p == '\0';
}

// The device's CPU classes, read on first use. They don't depend on the process's current
// cpuset (on Android it follows the app's state): the kernel limits each pin to it instead.
// Only when sysfs can't be read do they fall back to the CPUs this thread may use now.
const CoreSets& core_sets_once() {
    static const CoreSets sets = [] {
        cpu_set_t fallback;
        CPU_ZERO(&fallback);
        if (sched_getaffinity(0, sizeof fallback, &fallback) != 0 || CPU_COUNT(&fallback) == 0) {
            CPU_SET(0, &fallback);  // shortcut: no affinity either; assume one CPU
        }
        return classify_cores("/sys/devices/system/cpu", fallback);
    }();
    return sets;
}

const cpu_set_t* set_for(int32_t core) {
    const CoreSets& s = core_sets_once();
    if (core == PHAL_CORE_BIG) return &s.big;
    if (core == PHAL_CORE_LITTLE) return &s.little;
    return &s.all;
}

void* thread_main(void* arg) {
    auto* t = static_cast<phal_thread*>(arg);
    if (t->name[0]) pthread_setname_np(pthread_self(), t->name);
    if (pin_current_to(*set_for(t->core)) != 0)  // e.g. the app's cpuset holds none of them now
        log(PHAL_LOG_WARN, "thread_create: could not pin the new thread; it keeps its creator's cores");
    t->fn(t->user);
    return nullptr;
}

}  // namespace

bool parse_cpu_list(const char* text, cpu_set_t* out) {
    CPU_ZERO(out);
    const char* p = text;
    for (;;) {
        unsigned long first = 0, last = 0;
        if (!parse_number(p, kMaxCpus - 1, &first)) return false;
        last = first;
        if (*p == '-') {
            ++p;
            if (!parse_number(p, kMaxCpus - 1, &last) || last < first) return false;
        }
        for (unsigned long cpu = first; cpu <= last; ++cpu) CPU_SET(cpu, out);
        if (*p != ',') break;
        ++p;
    }
    return only_space(p);
}

CoreSets classify_cores(const char* cpu_dir, const cpu_set_t& fallback) {
    const std::string dir = cpu_dir;
    char text[256];
    CoreSets s;
    if (!read_small(dir + "/online", text, sizeof text) || !parse_cpu_list(text, &s.all)) {
        s.all = fallback;  // can't tell which CPUs are online
    }

    unsigned long freq[kMaxCpus] = {};  // 0: unknown
    unsigned long slowest = 0;
    for (int cpu = 0; cpu < kMaxCpus; ++cpu) {
        if (!CPU_ISSET(cpu, &s.all)) continue;
        const std::string path = dir + "/cpu" + std::to_string(cpu) + "/cpufreq/cpuinfo_max_freq";
        const char* p = text;
        unsigned long f = 0;
        if (read_small(path, text, sizeof text) && parse_number(p, ~0ul, &f) && only_space(p) && f) {
            freq[cpu] = f;
            if (!slowest || f < slowest) slowest = f;
        }
    }
    CPU_ZERO(&s.big);
    CPU_ZERO(&s.little);
    for (int cpu = 0; cpu < kMaxCpus; ++cpu) {
        if (!freq[cpu]) continue;  // unknown speed: in neither class, only in `all`
        CPU_SET(cpu, freq[cpu] == slowest ? &s.little : &s.big);
    }
    if (CPU_COUNT(&s.big) == 0) {  // one speed, or none known: every core is both
        s.big = s.all;
        s.little = s.all;
    }
    return s;
}

const CoreSets& core_sets() { return core_sets_once(); }

int pin_current_to(const cpu_set_t& set) {
    return sched_setaffinity(0, sizeof set, &set) == 0 ? 0 : -errno;
}

int thread_create(phal_thread_fn fn, void* user, const char* name, int32_t core, phal_thread** out) {
    if (!out) return PHAL_ERR_INVALID;
    *out = nullptr;
    if (!fn || !valid_core(core)) return PHAL_ERR_INVALID;
    set_for(core);  // classify before any thread pins itself
    auto* t = new (std::nothrow) phal_thread{};
    if (!t) return PHAL_ERR_NO_MEMORY;
    t->fn = fn;
    t->user = user;
    t->core = core;
    if (name) {
        std::size_t n = std::strlen(name);
        if (n > sizeof t->name - 1) {
            n = sizeof t->name - 1;
            while (n > 0 && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80) --n;  // whole UTF-8 characters
        }
        std::memcpy(t->name, name, n);
    }
    if (pthread_create(&t->handle, nullptr, thread_main, t) != 0) {
        delete t;
        return PHAL_ERR_NO_MEMORY;  // EAGAIN: out of threads or memory
    }
    *out = t;
    return PHAL_OK;
}

int thread_join(phal_thread* t) {
    if (!t) return PHAL_ERR_INVALID;
    if (pthread_join(t->handle, nullptr) != 0) return PHAL_ERR_STATE;  // EDEADLK: t itself
    delete t;
    return PHAL_OK;
}

int thread_pin_current(int32_t core) {
    if (!valid_core(core)) return PHAL_ERR_INVALID;
    return pin_current_to(*set_for(core)) == 0 ? PHAL_OK : PHAL_ERR_UNSUPPORTED;
}

uint32_t cpu_count(int32_t core) {
    if (!valid_core(core)) return 0;
    return static_cast<uint32_t>(CPU_COUNT(set_for(core)));
}

}  // namespace anqa
