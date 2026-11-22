// phal time and logging. The clock is CLOCK_MONOTONIC on Linux and Android; log lines go
// to stderr on Linux and to logcat (tag "anqa") on Android.
#include "host_internal.h"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <ctime>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace anqa {

namespace {
constexpr uint64_t kNsPerSecond = 1000000000u;
}

uint64_t time_ns() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * kNsPerSecond + static_cast<uint64_t>(ts.tv_nsec);
}

void sleep_ns(uint64_t ns) {
    if (ns == 0) return;
    // Sleep to an absolute deadline, so a signal that interrupts the sleep doesn't shorten it.
    const uint64_t now = time_ns();
    const uint64_t deadline = ns > UINT64_MAX - now ? UINT64_MAX : now + ns;
    timespec ts;
    ts.tv_sec = static_cast<time_t>(deadline / kNsPerSecond);
    ts.tv_nsec = static_cast<long>(deadline % kNsPerSecond);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
    }
}

void log(int32_t level, const char* message) {
    if (level < PHAL_LOG_DEBUG || level > PHAL_LOG_ERROR) level = PHAL_LOG_ERROR;
    if (!message) message = "(null)";
#ifdef __ANDROID__
    static constexpr int kPriority[] = {ANDROID_LOG_DEBUG, ANDROID_LOG_INFO, ANDROID_LOG_WARN,
                                        ANDROID_LOG_ERROR};
    __android_log_write(kPriority[level], "anqa", message);
#else
    static constexpr char kLetter[] = "DIWE";
    // One line per call: line breaks are written as \n and \r. Built in a stack buffer (no
    // allocation, nothing can throw back into a plugin) and written while holding the stream
    // lock, so lines from different threads don't mix.
    char buf[512];
    std::size_t n = 0;
    auto flush = [&] {
        // A signal handler without SA_RESTART can cut a write short; finish the line anyway.
        std::size_t done = 0;
        while (done < n) {
            errno = 0;
            done += std::fwrite(buf + done, 1, n - done, stderr);
            if (done < n) {
                if (errno != EINTR) break;
                std::clearerr(stderr);
            }
        }
        n = 0;
    };
    auto put = [&](char c) {
        if (n == sizeof buf) flush();
        buf[n++] = c;
    };
    flockfile(stderr);
    put('[');
    put(kLetter[level]);
    put(']');
    put(' ');
    for (const char* c = message; *c; ++c) {
        if (*c == '\n' || *c == '\r') {
            put('\\');
            put(*c == '\n' ? 'n' : 'r');
        } else {
            put(*c);
        }
    }
    put('\n');
    flush();
    funlockfile(stderr);
#endif
}

}  // namespace anqa
