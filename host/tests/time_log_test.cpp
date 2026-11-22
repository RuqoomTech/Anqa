// phal time and logging through the host table: the clock never goes backwards, sleeps last
// at least as long as asked (even when a signal interrupts them), and log lines are exact.
#include "anqa_host.h"
#include "check.h"

#include <csignal>
#include <cstdio>
#include <string>
#include <sys/time.h>
#include <unistd.h>

namespace {

constexpr uint64_t kMs = 1000000u;
// Upper bound for sleeps: generous, since CI machines can be slow to wake a thread.
constexpr uint64_t kSlack = 200 * kMs;

void check_clock(const phal_api* api) {
    uint64_t prev = api->time_ns();
    CHECK(prev != 0);
    bool backwards = false;
    for (int i = 0; i < 100000; ++i) {
        const uint64_t now = api->time_ns();
        if (now < prev) backwards = true;
        prev = now;
    }
    CHECK(!backwards);
}

uint64_t timed_sleep(const phal_api* api, uint64_t ns) {
    const uint64_t start = api->time_ns();
    api->sleep_ns(ns);
    const uint64_t slept = api->time_ns() - start;
    std::fprintf(stderr, "sleep_ns(%llu) took %llu ns\n", static_cast<unsigned long long>(ns),
                 static_cast<unsigned long long>(slept));
    return slept;
}

void check_sleep(const phal_api* api) {
    const uint64_t slept = timed_sleep(api, 20 * kMs);
    CHECK(slept >= 20 * kMs);
    CHECK(slept < 20 * kMs + kSlack);
    CHECK(timed_sleep(api, 0) < 50 * kMs);

    // A signal 5 ms in interrupts the sleep; it must still last the full 20 ms.
    struct sigaction action = {};
    action.sa_handler = [](int) {};
    sigemptyset(&action.sa_mask);
    CHECK_EQ(sigaction(SIGALRM, &action, nullptr), 0);
    itimerval timer = {};
    timer.it_value.tv_usec = 5000;
    CHECK_EQ(setitimer(ITIMER_REAL, &timer, nullptr), 0);
    const uint64_t interrupted = timed_sleep(api, 20 * kMs);
    CHECK(interrupted >= 20 * kMs);
    CHECK(interrupted < 20 * kMs + kSlack);
}

#ifndef __ANDROID__
// Linux writes to stderr: point stderr at a temporary file and read back what was logged.
void check_log(const phal_api* api) {
    std::FILE* capture = std::tmpfile();
    CHECK(capture != nullptr);
    if (!capture) return;
    std::fflush(stderr);
    const int saved = dup(fileno(stderr));
    CHECK(saved >= 0);
    CHECK(dup2(fileno(capture), fileno(stderr)) >= 0);

    api->log(PHAL_LOG_DEBUG, "debug");
    api->log(PHAL_LOG_INFO, "info");
    api->log(PHAL_LOG_WARN, "warn");
    api->log(PHAL_LOG_ERROR, "error");
    api->log(7, "too high");
    api->log(-1, "too low");
    api->log(PHAL_LOG_INFO, nullptr);
    phal_logf(api, PHAL_LOG_WARN, "%d pads", 2);
    phal_logf(api, PHAL_LOG_INFO, "two\nlines\r\n");  // still one line, breaks escaped

    std::fflush(stderr);
    dup2(saved, fileno(stderr));
    close(saved);

    std::string logged;
    std::rewind(capture);
    for (int c; (c = std::fgetc(capture)) != EOF;) logged += static_cast<char>(c);
    std::fclose(capture);
    CHECK_EQ(logged,
             "[D] debug\n[I] info\n[W] warn\n[E] error\n[E] too high\n[E] too low\n"
             "[I] (null)\n[W] 2 pads\n[I] two\\nlines\\r\\n\n");
}
#endif

}  // namespace

int main() {
    const phal_api* api = anqa_host_api();
    check_clock(api);
    check_sleep(api);
#ifndef __ANDROID__
    check_log(api);
#endif
    return check_result();
}
