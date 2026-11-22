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
// Upper bound for sleeps: loose, since a busy CI machine can be slow to wake a thread. A
// sleep that never ends is caught by the test's ctest timeout instead.
constexpr uint64_t kSlack = 1000 * kMs;

volatile std::sig_atomic_t g_alarms = 0;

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
    return api->time_ns() - start;
}

void report(uint64_t ns, uint64_t slept) {
    std::fprintf(stderr, "sleep_ns(%llu) took %llu ns\n", static_cast<unsigned long long>(ns),
                 static_cast<unsigned long long>(slept));
}

void check_sleep(const phal_api* api) {
    const uint64_t slept = timed_sleep(api, 20 * kMs);
    report(20 * kMs, slept);
    CHECK(slept >= 20 * kMs);
    CHECK(slept < 20 * kMs + kSlack);
    const uint64_t none = timed_sleep(api, 0);
    report(0, none);
    CHECK(none < 50 * kMs);

    // A signal every 2 ms interrupts a 50 ms sleep many times; it must still last 50 ms.
    // Repeating the signal makes sure some land while the sleep is running.
    struct sigaction action = {};
    action.sa_handler = [](int) { g_alarms = g_alarms + 1; };
    sigemptyset(&action.sa_mask);
    CHECK_EQ(sigaction(SIGALRM, &action, nullptr), 0);
    itimerval timer = {};
    timer.it_value.tv_usec = 2000;
    timer.it_interval.tv_usec = 2000;
    CHECK_EQ(setitimer(ITIMER_REAL, &timer, nullptr), 0);
    const uint64_t interrupted = timed_sleep(api, 50 * kMs);
    const itimerval off = {};
    CHECK_EQ(setitimer(ITIMER_REAL, &off, nullptr), 0);  // before printing anything
    report(50 * kMs, interrupted);
    CHECK(g_alarms >= 5);
    CHECK(interrupted >= 50 * kMs);
    CHECK(interrupted < 50 * kMs + kSlack);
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
    // Longer than the host's 512-byte line buffer, with an escape split across its end.
    std::string long_message(1200, 'x');
    long_message[507] = '\n';
    api->log(PHAL_LOG_DEBUG, long_message.c_str());

    std::fflush(stderr);
    dup2(saved, fileno(stderr));
    close(saved);

    std::string logged;
    std::rewind(capture);
    for (int c; (c = std::fgetc(capture)) != EOF;) logged += static_cast<char>(c);
    std::fclose(capture);
    const std::string long_line =
        "[D] " + std::string(507, 'x') + "\\n" + std::string(1200 - 508, 'x') + "\n";
    CHECK_EQ(logged,
             "[D] debug\n[I] info\n[W] warn\n[E] error\n[E] too high\n[E] too low\n"
             "[I] (null)\n[W] 2 pads\n[I] two\\nlines\\r\\n\n" + long_line);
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
