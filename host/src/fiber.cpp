// phal fibers. A fiber is a saved stack pointer plus, for fibers made by fiber_create, an
// mmap'd stack with a guard page below it. The switch itself is assembly per architecture
// (fiber_x86_64.S); other architectures keep refusing until their switch lands (#29).
#include "host_internal.h"

#include <cstdlib>
#include <new>

#if defined(__x86_64__)

#include <atomic>
#include <cstdint>
#include <cstring>

#include <sched.h>
#include <sys/mman.h>
#include <unistd.h>

struct phal_fiber {
    void* sp;                   // saved stack pointer while the fiber isn't running
    void* map;                  // the mapping (guard page first), or nullptr for a thread fiber
    std::size_t map_size;
    std::atomic<int> state;     // kIdle, kRunning or kLeaving
};

extern "C" {
void anqa_fiber_swap(void** save_sp, void* load_sp);
void anqa_fiber_entry();
void anqa_fiber_after_switch();
[[noreturn]] void anqa_fiber_returned();
}

namespace anqa {
namespace {

constexpr std::size_t kDefaultStack = 256 * 1024;
// psABI start-up values: round to nearest, all exceptions masked.
constexpr uint32_t kDefaultMxcsr = 0x1F80;
constexpr uint16_t kDefaultFpuCw = 0x037F;

// Fiber states. kLeaving: its thread is switching away but may still be on its stack; it
// becomes kIdle once the next fiber runs (anqa_fiber_after_switch).
constexpr int kIdle = 0;
constexpr int kRunning = 1;
constexpr int kLeaving = 2;

thread_local phal_fiber* t_current = nullptr;
thread_local phal_fiber* t_previous = nullptr;  // the fiber this thread just left

// The thread's own fiber, freed at thread exit if fiber_destroy didn't free it.
struct ThreadFiber {
    phal_fiber* fiber = nullptr;
    ~ThreadFiber() { delete fiber; }
};
thread_local ThreadFiber t_thread;

[[noreturn]] void fatal(const char* message) {
    log(PHAL_LOG_ERROR, message);
    std::abort();
}

// Takes a fiber that isn't running for the caller: idle becomes running. Waits out kLeaving,
// a fiber another thread is just switching off. A running fiber is misuse.
void claim(phal_fiber* f, const char* running_message) {
    int expected = kIdle;
    while (!f->state.compare_exchange_weak(expected, kRunning)) {
        if (expected == kRunning) fatal(running_message);
        if (expected == kLeaving) sched_yield();
        expected = kIdle;
    }
}

}  // namespace

int fiber_from_thread(phal_fiber** out) {
    if (!out) return PHAL_ERR_INVALID;
    if (!t_thread.fiber) {
        phal_fiber* f = new (std::nothrow) phal_fiber{nullptr, nullptr, 0, {kRunning}};
        if (!f) {
            *out = nullptr;
            return PHAL_ERR_NO_MEMORY;
        }
        t_thread.fiber = f;
        t_current = f;
    }
    *out = t_thread.fiber;
    return PHAL_OK;
}

int fiber_create(std::size_t stack_size, phal_fiber_fn fn, void* user, phal_fiber** out) {
    if (!out) return PHAL_ERR_INVALID;
    *out = nullptr;
    if (!fn) return PHAL_ERR_INVALID;
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    std::size_t size = stack_size ? stack_size : kDefaultStack;
    if (size > SIZE_MAX - 2 * page) return PHAL_ERR_NO_MEMORY;
    size = (size + page - 1) / page * page;
    const std::size_t map_size = size + page;
    void* map = mmap(nullptr, map_size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (map == MAP_FAILED) return PHAL_ERR_NO_MEMORY;
    if (mprotect(map, page, PROT_NONE) != 0) {  // the guard page; stacks grow down into it
        munmap(map, map_size);
        return PHAL_ERR_NO_MEMORY;
    }
    phal_fiber* f = new (std::nothrow) phal_fiber{nullptr, map, map_size, {kIdle}};
    if (!f) {
        munmap(map, map_size);
        return PHAL_ERR_NO_MEMORY;
    }
    // The frame anqa_fiber_swap pops, from its stack pointer up: MXCSR and the x87 control
    // word, r15, r14, r13 = user, r12 = fn, rbx, rbp = 0, return address = anqa_fiber_entry.
    // 16 spare bytes at the top leave rsp 16-byte aligned after that return.
    char* top = static_cast<char*>(map) + map_size;
    uint64_t* frame = reinterpret_cast<uint64_t*>(top - 16 - 8 * 8);
    std::memset(frame, 0, 8 * 8);
    std::memcpy(frame, &kDefaultMxcsr, sizeof kDefaultMxcsr);
    std::memcpy(reinterpret_cast<char*>(frame) + 4, &kDefaultFpuCw, sizeof kDefaultFpuCw);
    frame[3] = reinterpret_cast<uint64_t>(user);
    frame[4] = reinterpret_cast<uint64_t>(fn);
    frame[7] = reinterpret_cast<uint64_t>(&anqa_fiber_entry);
    f->sp = frame;
    *out = f;
    return PHAL_OK;
}

void fiber_switch(phal_fiber* to) {
    phal_fiber* from = t_current;
    if (!from) fatal("fiber_switch: call fiber_from_thread on this thread first");
    if (!to) fatal("fiber_switch: NULL fiber");
    if (to == from) return;
    // A thread's own fiber holds that thread's original stack: only its thread may resume it.
    if (!to->map && to != t_thread.fiber) fatal("fiber_switch: another thread's own fiber");
    claim(to, "fiber_switch: that fiber is running on another thread");
    from->state.store(kLeaving);
    t_previous = from;
    t_current = to;
    anqa_fiber_swap(&from->sp, to->sp);
    // Back on `from`, maybe on another thread; the call reads that thread's variables.
    anqa_fiber_after_switch();
}

phal_fiber* fiber_current() { return t_current; }

void fiber_destroy(phal_fiber* f) {
    if (!f) return;
    if (f == t_current) {
        if (f->map) fatal("fiber_destroy: the running fiber");
        t_current = nullptr;  // the thread's own fiber: back to a plain thread
    } else if (!f->map) {
        // A suspended thread fiber holds the thread's original stack, still in use below.
        fatal("fiber_destroy: a thread's own fiber, other than by that thread while it runs");
    } else {
        // Claimed first, so a switch to it racing with this destroy aborts instead of
        // running on a freed stack.
        claim(f, "fiber_destroy: that fiber is running on another thread");
    }
    if (f == t_thread.fiber) t_thread.fiber = nullptr;
    if (f->map) munmap(f->map, f->map_size);
    delete f;
}

}  // namespace anqa

// Runs on the fiber just switched to: only now is the old one's stack free to resume.
extern "C" __attribute__((noinline)) void anqa_fiber_after_switch() {
    anqa::t_previous->state.store(anqa::kIdle);
    anqa::t_previous = nullptr;
}

extern "C" void anqa_fiber_returned() { anqa::fatal("fiber function returned"); }

#else  // no switch for this architecture yet

namespace anqa {

int fiber_from_thread(phal_fiber** out) {
    if (out) *out = nullptr;
    return PHAL_ERR_UNSUPPORTED;
}

int fiber_create(std::size_t, phal_fiber_fn, void*, phal_fiber** out) {
    if (out) *out = nullptr;
    return PHAL_ERR_UNSUPPORTED;
}

void fiber_switch(phal_fiber*) {}
phal_fiber* fiber_current() { return nullptr; }
void fiber_destroy(phal_fiber*) {}

}  // namespace anqa

#endif
