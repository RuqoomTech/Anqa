// phal fibers through the host table (x86-64): ping-pong order and fiber_current, callee-saved
// registers and FP control state kept per fiber, stack alignment and size, the guard page,
// misuse that must abort, fibers on two threads at once, a fiber resumed on another thread,
// and freeing fibers.
#include "anqa_host.h"
#include "check.h"

#include <immintrin.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
void test_switch_keep(phal_fiber* to, void (*sw)(phal_fiber*), uint64_t out[6]);
void test_switch_clobber(phal_fiber* to, void (*sw)(phal_fiber*));
}

namespace {

const phal_api* api;
phal_fiber* g_main;  // the main thread's fiber

uint32_t mxcsr_control() { return _mm_getcsr() & 0xFFC0u; }  // without the sticky flags
uint16_t fpu_cw() {
    uint16_t cw;
    asm volatile("fnstcw %0" : "=m"(cw));
    return cw;
}
void set_fpu_cw(uint16_t cw) { asm volatile("fldcw %0" : : "m"(cw)); }

// Recursion that touches every frame, about 0.5 KiB of stack per level. Returns 0 if every
// frame kept its byte.
int deep(int n) {
    volatile char buf[512];
    buf[0] = static_cast<char>(n);
    const int below = n == 0 ? 0 : deep(n - 1);
    return below + (buf[0] != static_cast<char>(n));
}

// ---- Ping-pong: thread fiber -> A -> B -> thread fiber, many times ----
struct PingPong {
    phal_fiber* home = nullptr;
    phal_fiber* a = nullptr;
    phal_fiber* b = nullptr;
    std::string trace;
    bool current_ok = true;
};

void ping(void* user) {
    auto* p = static_cast<PingPong*>(user);
    for (;;) {
        if (api->fiber_current() != p->a) p->current_ok = false;
        p->trace += 'a';
        api->fiber_switch(p->b);
    }
}

void pong(void* user) {
    auto* p = static_cast<PingPong*>(user);
    for (;;) {
        if (api->fiber_current() != p->b) p->current_ok = false;
        p->trace += 'b';
        api->fiber_switch(p->home);
    }
}

// Runs the ping-pong on the calling thread. Returns true if everything matched.
bool run_ping_pong(int rounds) {
    PingPong p;
    if (api->fiber_from_thread(&p.home) != PHAL_OK) return false;
    if (api->fiber_create(0, ping, &p, &p.a) != PHAL_OK) return false;
    if (api->fiber_create(0, pong, &p, &p.b) != PHAL_OK) return false;
    std::string expected;
    for (int i = 0; i < rounds; ++i) {
        api->fiber_switch(p.a);
        if (api->fiber_current() != p.home) p.current_ok = false;
        p.trace += 'm';
        expected += "abm";
    }
    api->fiber_destroy(p.a);
    api->fiber_destroy(p.b);
    return p.current_ok && p.trace == expected;
}

void check_basics() {
    CHECK(api->fiber_current() == nullptr);  // before fiber_from_thread
    CHECK_EQ(api->fiber_from_thread(nullptr), PHAL_ERR_INVALID);
    CHECK_EQ(api->fiber_from_thread(&g_main), PHAL_OK);
    CHECK(g_main != nullptr);
    CHECK(api->fiber_current() == g_main);
    phal_fiber* again = nullptr;
    CHECK_EQ(api->fiber_from_thread(&again), PHAL_OK);
    CHECK(again == g_main);  // the same fiber

    static char sentinel;
    phal_fiber* f = reinterpret_cast<phal_fiber*>(&sentinel);
    CHECK_EQ(api->fiber_create(0, nullptr, nullptr, &f), PHAL_ERR_INVALID);
    CHECK(f == nullptr);
    CHECK_EQ(api->fiber_create(0, ping, nullptr, nullptr), PHAL_ERR_INVALID);
    f = reinterpret_cast<phal_fiber*>(&sentinel);
    CHECK_EQ(api->fiber_create(SIZE_MAX, ping, nullptr, &f), PHAL_ERR_NO_MEMORY);
    CHECK(f == nullptr);
    api->fiber_switch(g_main);  // to itself: nothing happens
    CHECK(api->fiber_current() == g_main);
    api->fiber_destroy(nullptr);  // no-op
}

// ---- Callee-saved registers ----
void clobberer(void*) {
    for (;;) test_switch_clobber(g_main, api->fiber_switch);
}

void check_registers() {
    phal_fiber* f = nullptr;
    CHECK_EQ(api->fiber_create(0, clobberer, nullptr, &f), PHAL_OK);
    if (!f) return;
    for (int round = 0; round < 3; ++round) {  // the first switch starts it, later ones resume
        uint64_t out[6] = {};
        test_switch_keep(f, api->fiber_switch, out);
        CHECK_EQ(out[0], 0x1111111111111111u);  // rbx
        CHECK_EQ(out[1], 0x2222222222222222u);  // rbp
        CHECK_EQ(out[2], 0x3333333333333333u);  // r12
        CHECK_EQ(out[3], 0x4444444444444444u);  // r13
        CHECK_EQ(out[4], 0x5555555555555555u);  // r14
        CHECK_EQ(out[5], 0x6666666666666666u);  // r15
    }
    api->fiber_destroy(f);
}

// ---- FP control state: MXCSR and the x87 control word ----
struct Fp {
    phal_fiber* a = nullptr;
    phal_fiber* b = nullptr;
    uint32_t a_start_mxcsr = 0, b_start_mxcsr = 0;
    uint16_t a_start_cw = 0, b_start_cw = 0;
    bool ok = true;
};

void fp_a(void* user) {  // round toward zero
    auto* fp = static_cast<Fp*>(user);
    fp->a_start_mxcsr = mxcsr_control();
    fp->a_start_cw = fpu_cw();
    _mm_setcsr(0x7F80);
    set_fpu_cw(0x0F7F);
    for (;;) {
        api->fiber_switch(fp->b);
        if (mxcsr_control() != 0x7F80 || fpu_cw() != 0x0F7F) fp->ok = false;
    }
}

void fp_b(void* user) {  // round up
    auto* fp = static_cast<Fp*>(user);
    fp->b_start_mxcsr = mxcsr_control();
    fp->b_start_cw = fpu_cw();
    _mm_setcsr(0x5F80);
    set_fpu_cw(0x0B7F);
    for (;;) {
        api->fiber_switch(g_main);
        if (mxcsr_control() != 0x5F80 || fpu_cw() != 0x0B7F) fp->ok = false;
    }
}

void check_fp_state() {
    const uint32_t saved_mxcsr = _mm_getcsr();
    const uint16_t saved_cw = fpu_cw();
    _mm_setcsr(0x3F80);  // round down; new fibers must not inherit it
    set_fpu_cw(0x077F);
    Fp fp;
    CHECK_EQ(api->fiber_create(0, fp_a, &fp, &fp.a), PHAL_OK);
    CHECK_EQ(api->fiber_create(0, fp_b, &fp, &fp.b), PHAL_OK);
    if (fp.a && fp.b) {
        for (int i = 0; i < 5; ++i) {
            api->fiber_switch(fp.a);
            CHECK_EQ(mxcsr_control(), 0x3F80u);
            CHECK_EQ(fpu_cw(), 0x077Fu);
        }
        CHECK(fp.ok);
        CHECK_EQ(fp.a_start_mxcsr, 0x1F80u);  // psABI defaults
        CHECK_EQ(fp.a_start_cw, 0x037Fu);
        CHECK_EQ(fp.b_start_mxcsr, 0x1F80u);
        CHECK_EQ(fp.b_start_cw, 0x037Fu);
    }
    api->fiber_destroy(fp.a);
    api->fiber_destroy(fp.b);
    _mm_setcsr(saved_mxcsr);
    set_fpu_cw(saved_cw);
}

// ---- Stack: alignment, usable size, guard page ----
struct StackInfo {
    uintptr_t frame = 0;
    uintptr_t local = 0;
    std::string printed;
    int depth_result = -1;
};

void stack_user(void* user) {
    auto* s = static_cast<StackInfo*>(user);
    volatile char here = 0;
    s->local = reinterpret_cast<uintptr_t>(&here);
    s->frame = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", 2.5 * static_cast<double>(here + 1));  // SSE, aligned
    s->printed = buf;
    s->depth_result = deep(350);  // about 180 KiB of the 256 KiB stack
    for (;;) api->fiber_switch(g_main);
}

// From /proc/self/maps: the permissions of the mapping holding `addr`, and of the one right
// below it if it ends where that one starts ("" if none).
void maps_around(uintptr_t addr, std::string* perms, std::string* below_perms,
                 uintptr_t* below_size) {
    perms->clear();
    below_perms->clear();
    *below_size = 0;
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return;
    char line[512];
    uintptr_t prev_start = 0, prev_end = 0;
    char prev_perms[8] = "";
    while (std::fgets(line, sizeof line, maps)) {
        unsigned long start = 0, end = 0;
        char p[8] = "";
        if (std::sscanf(line, "%lx-%lx %7s", &start, &end, p) != 3) continue;
        if (addr >= start && addr < end) {
            *perms = p;
            if (prev_end == start) {
                *below_perms = prev_perms;
                *below_size = prev_end - prev_start;
            }
            break;
        }
        prev_start = start;
        prev_end = end;
        std::strcpy(prev_perms, p);
    }
    std::fclose(maps);
}

void check_stack() {
    StackInfo s;
    phal_fiber* f = nullptr;
    CHECK_EQ(api->fiber_create(0, stack_user, &s, &f), PHAL_OK);
    if (!f) return;
    api->fiber_switch(f);
    CHECK_EQ(s.frame % 16, 0u);  // after `push rbp`, rbp is 16-byte aligned by the psABI
    CHECK_EQ(s.printed, "2.50");
    CHECK_EQ(s.depth_result, 0);
    std::string perms, below;
    uintptr_t below_size = 0;
    maps_around(s.local, &perms, &below, &below_size);
    CHECK_EQ(perms, "rw-p");
    CHECK_EQ(below, "---p");  // the guard page
    CHECK_EQ(below_size, static_cast<uintptr_t>(sysconf(_SC_PAGESIZE)));
    api->fiber_destroy(f);
}

// ---- Many fibers, and freeing the thread's own ----
void bounce(void*) {
    for (;;) api->fiber_switch(g_main);
}

void check_destroy() {
    for (int i = 0; i < 1000; ++i) {
        phal_fiber* f = nullptr;
        if (api->fiber_create(64 * 1024, bounce, nullptr, &f) != PHAL_OK) {
            CHECK(false);
            break;
        }
        if (i % 2) api->fiber_switch(f);  // half of them started
        api->fiber_destroy(f);
    }
    CHECK(api->fiber_current() == g_main);
}

// ---- Misuse and overflow: each in a child process that must die by a signal ----
// Runs body in a child process and returns the signal that ended it (0 if none). With
// `expect`, the child's stderr must contain it, or the result is -2: the right signal for the
// wrong reason doesn't count.
int child_signal(void (*body)(), const char* expect = nullptr) {
    int err[2];
    if (pipe(err) != 0) return -1;
    std::fflush(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        const rlimit no_core = {0, 0};
        setrlimit(RLIMIT_CORE, &no_core);
        dup2(err[1], STDERR_FILENO);
        close(err[0]);
        close(err[1]);
        alarm(10);  // a hang ends as SIGALRM, not the expected signal
        body();
        _exit(0);
    }
    close(err[1]);
    std::string text;
    char buf[256];
    ssize_t n;
    while ((n = read(err[0], buf, sizeof buf)) > 0) text.append(buf, static_cast<std::size_t>(n));
    close(err[0]);
    int status = 0;
    if (pid < 0 || waitpid(pid, &status, 0) != pid) return -1;
    if (expect && text.find(expect) == std::string::npos) {
        std::fprintf(stderr, "child stderr lacks \"%s\": %s\n", expect, text.c_str());
        return -2;
    }
    return WIFSIGNALED(status) ? WTERMSIG(status) : 0;
}

void overflow(void*) {
    deep(1 << 20);  // far past 64 KiB
    for (;;) api->fiber_switch(g_main);
}

void returns(void*) {}

void destroys_itself(void*) {
    api->fiber_destroy(api->fiber_current());
    for (;;) api->fiber_switch(g_main);
}

// For the cross-thread death tests (each runs in its own child process).
std::atomic<phal_fiber*> g_published{nullptr};
phal_fiber* volatile g_other_home = nullptr;

void publish_and_wait(void*) {
    g_published = api->fiber_current();
    for (;;) pause();
}

void destroys_thread_fiber(void*) {
    api->fiber_destroy(g_main);  // suspended: the thread's stack is still in use
    for (;;) api->fiber_switch(g_main);
}

void check_death() {
    CHECK_EQ(child_signal([] {
        phal_fiber* f = nullptr;
        if (api->fiber_create(64 * 1024, overflow, nullptr, &f) == PHAL_OK) api->fiber_switch(f);
    }), SIGSEGV);
    CHECK_EQ(child_signal([] {
        phal_fiber* f = nullptr;
        if (api->fiber_create(0, returns, nullptr, &f) == PHAL_OK) api->fiber_switch(f);
    }, "fiber function returned"), SIGABRT);
    CHECK_EQ(child_signal([] {
        phal_fiber* f = nullptr;
        if (api->fiber_create(0, destroys_itself, nullptr, &f) == PHAL_OK) api->fiber_switch(f);
    }, "fiber_destroy: the running fiber"), SIGABRT);
    CHECK_EQ(child_signal([] {
        phal_fiber* f = nullptr;
        if (api->fiber_create(0, destroys_thread_fiber, nullptr, &f) == PHAL_OK)
            api->fiber_switch(f);
    }, "a thread's own fiber"), SIGABRT);
    CHECK_EQ(child_signal([] {  // another thread's own fiber
        static std::atomic<phal_fiber*> other{nullptr};
        std::thread t([] {
            phal_fiber* mine = nullptr;
            if (api->fiber_from_thread(&mine) != PHAL_OK) return;
            other = mine;
            for (;;) pause();
        });
        t.detach();
        while (!other) std::this_thread::yield();
        api->fiber_destroy(other);
    }, "a thread's own fiber"), SIGABRT);
    CHECK_EQ(child_signal([] { api->fiber_switch(nullptr); }, "NULL fiber"), SIGABRT);
    CHECK_EQ(child_signal([] {  // a fresh thread that never called fiber_from_thread
        std::thread t([] {
            phal_fiber* f = nullptr;
            if (api->fiber_create(0, bounce, nullptr, &f) == PHAL_OK) api->fiber_switch(f);
        });
        t.join();
    }, "fiber_from_thread on this thread first"), SIGABRT);
    CHECK_EQ(child_signal([] {  // a fiber another thread is running
        std::thread t([] {
            phal_fiber* mine = nullptr;
            phal_fiber* busy = nullptr;
            if (api->fiber_from_thread(&mine) != PHAL_OK) return;
            if (api->fiber_create(0, publish_and_wait, nullptr, &busy) == PHAL_OK)
                api->fiber_switch(busy);
        });
        t.detach();
        while (!g_published) std::this_thread::yield();
        api->fiber_switch(g_published);
    }, "running on another thread"), SIGABRT);
    CHECK_EQ(child_signal([] {  // another thread's own fiber, suspended
        std::thread t([] {
            phal_fiber* mine = nullptr;
            phal_fiber* away = nullptr;
            if (api->fiber_from_thread(&mine) != PHAL_OK) return;
            g_other_home = mine;
            if (api->fiber_create(0, publish_and_wait, nullptr, &away) == PHAL_OK)
                api->fiber_switch(away);
        });
        t.detach();
        while (!g_published) std::this_thread::yield();  // the thread has left its own fiber
        api->fiber_switch(g_other_home);
    }, "another thread's own fiber"), SIGABRT);
}

// ---- A fiber suspended on one thread and resumed on another ----
struct Migrant {
    phal_fiber* self = nullptr;
    phal_fiber* home = nullptr;  // the thread fiber to go back to
    std::thread::id ran_on[2];
    int runs = 0;
    bool current_ok = true;
};

void migrant(void* user) {
    auto* m = static_cast<Migrant*>(user);
    for (;;) {
        if (api->fiber_current() != m->self) m->current_ok = false;
        if (m->runs < 2) m->ran_on[m->runs] = std::this_thread::get_id();
        ++m->runs;
        api->fiber_switch(m->home);
    }
}

void check_migration() {
    Migrant m;
    CHECK_EQ(api->fiber_create(0, migrant, &m, &m.self), PHAL_OK);
    if (!m.self) return;
    std::thread::id ids[2];
    bool home_ok[2] = {false, false};
    for (int t = 0; t < 2; ++t) {  // one thread after the other, the same fiber
        std::thread th([&, t] {
            ids[t] = std::this_thread::get_id();
            if (api->fiber_from_thread(&m.home) != PHAL_OK) return;
            api->fiber_switch(m.self);
            home_ok[t] = api->fiber_current() == m.home;
            api->fiber_destroy(m.home);
        });
        th.join();
    }
    CHECK_EQ(m.runs, 2);
    CHECK(m.current_ok);
    CHECK(home_ok[0] && home_ok[1]);
    CHECK(m.ran_on[0] == ids[0] && m.ran_on[1] == ids[1]);
    api->fiber_destroy(m.self);  // idle, so any thread may free it
}

// ---- Handoff: two threads take turns running one fiber, as a work-stealing scheduler
// would. Each passes the turn on from its own fiber, once the shared one has switched away
// (phal.h); the other thread may resume it at once ----
struct Handoff {
    phal_fiber* self = nullptr;
    phal_fiber* home[2] = {nullptr, nullptr};
    std::atomic<int> turn{0};
    std::atomic<bool> done{false};
    int runner = 0;
    int runs = 0;
};

void handed(void* user) {
    auto* h = static_cast<Handoff*>(user);
    for (;;) {
        ++h->runs;
        api->fiber_switch(h->home[h->runner]);
    }
}

void check_handoff() {
    constexpr int kRuns = 20000;
    Handoff h;
    CHECK_EQ(api->fiber_create(0, handed, &h, &h.self), PHAL_OK);
    if (!h.self) return;
    std::thread threads[2];
    for (int t = 0; t < 2; ++t) {
        threads[t] = std::thread([&h, t] {
            if (api->fiber_from_thread(&h.home[t]) != PHAL_OK) {
                h.done = true;
                return;
            }
            for (;;) {
                while (h.turn != t && !h.done) std::this_thread::yield();
                if (h.done) break;
                if (h.runs >= kRuns) {
                    h.done = true;
                    break;
                }
                h.runner = t;
                api->fiber_switch(h.self);
                h.turn = 1 - t;  // the shared fiber is off this thread now
            }
            api->fiber_destroy(h.home[t]);
        });
    }
    for (std::thread& th : threads) th.join();
    CHECK_EQ(h.runs, kRuns);
    api->fiber_destroy(h.self);
}

// ---- Two threads, each with its own fibers ----
void check_threads() {
    bool ok[2] = {false, false};
    phal_fiber* after[2] = {nullptr, nullptr};
    std::thread threads[2];
    for (int t = 0; t < 2; ++t) {
        threads[t] = std::thread([&, t] {
            ok[t] = run_ping_pong(10000);
            phal_fiber* own = nullptr;
            api->fiber_from_thread(&own);
            api->fiber_destroy(own);  // back to a plain thread
            after[t] = api->fiber_current();
        });
    }
    for (std::thread& th : threads) th.join();
    for (int t = 0; t < 2; ++t) {
        CHECK(ok[t]);
        CHECK(after[t] == nullptr);
    }
    CHECK(api->fiber_current() == g_main);  // untouched by the other threads
}

}  // namespace

int main() {
    api = anqa_host_api();
    check_basics();
    if (check_failures()) return check_result();
    CHECK(run_ping_pong(10000));
    check_registers();
    check_fp_state();
    check_stack();
    check_destroy();
    check_death();
    check_threads();
    check_migration();
    check_handoff();

    api->fiber_destroy(g_main);  // the main thread is a plain thread again
    CHECK(api->fiber_current() == nullptr);
    phal_fiber* again = nullptr;
    CHECK_EQ(api->fiber_from_thread(&again), PHAL_OK);
    CHECK(again != nullptr && api->fiber_current() == again);
    api->fiber_destroy(again);
    return check_result();
}
