// The host's ThreadPool: every task runs exactly once, workers run at the same time,
// wait_idle, shutdown runs everything still queued (also tasks queued by tasks), pinned
// workers, and refused submits.
#include "affinity.h"
#include "anqa_host.h"
#include "check.h"
#include "host_internal.h"
#include "thread_pool.h"

#include <atomic>
#include <memory>
#include <string>

#include <sched.h>

namespace {

const phal_api* api;
cpu_set_t g_start;  // the test's affinity at start, which the pools' creator keeps

void bump(void* user) { static_cast<std::atomic<int>*>(user)->fetch_add(1); }

void check_all_run() {
    constexpr int kTasks = 10000;
    auto counts = std::make_unique<std::atomic<int>[]>(kTasks);
    {
        anqa::ThreadPool pool(4, PHAL_CORE_ANY);
        CHECK_EQ(pool.size(), 4u);
        for (int i = 0; i < kTasks; ++i) CHECK(pool.submit(bump, &counts[i]));
        pool.wait_idle();
        int once = 0;
        for (int i = 0; i < kTasks; ++i) once += counts[i].load() == 1;
        CHECK_EQ(once, kTasks);
        pool.wait_idle();  // already idle: returns at once
    }
    int once = 0;
    for (int i = 0; i < kTasks; ++i) once += counts[i].load() == 1;
    CHECK_EQ(once, kTasks);  // none ran twice on shutdown
}

// Four tasks that each wait for all four to arrive: only four workers at once can finish them.
struct Gather {
    std::atomic<int> arrived{0};
    std::atomic<int> met{0};
};

void gather(void* user) {
    auto* g = static_cast<Gather*>(user);
    g->arrived.fetch_add(1);
    const uint64_t deadline = api->time_ns() + 10'000'000'000ull;
    while (g->arrived.load() < 4 && api->time_ns() < deadline) sched_yield();
    if (g->arrived.load() == 4) g->met.fetch_add(1);
}

void check_parallel() {
    Gather g;
    anqa::ThreadPool pool(4, PHAL_CORE_ANY);
    for (int i = 0; i < 4; ++i) CHECK(pool.submit(gather, &g));
    pool.wait_idle();
    CHECK_EQ(g.met.load(), 4);
}

void slow_bump(void* user) {
    api->sleep_ns(100'000);
    bump(user);
}

struct Chain {
    anqa::ThreadPool* pool = nullptr;
    std::atomic<int> count{0};
};

void chain_second(void* user) { static_cast<Chain*>(user)->count.fetch_add(1); }

void chain_first(void* user) {
    auto* c = static_cast<Chain*>(user);
    api->sleep_ns(1'000'000);  // the pool is shutting down by now
    c->count.fetch_add(1);
    CHECK(c->pool->submit(chain_second, c));
}

void check_shutdown() {
    std::atomic<int> count{0};
    {
        anqa::ThreadPool pool(1, PHAL_CORE_ANY);
        for (int i = 0; i < 100; ++i) CHECK(pool.submit(slow_bump, &count));
    }  // about 10 ms of work still queued here
    CHECK_EQ(count.load(), 100);

    Chain c;
    {
        anqa::ThreadPool pool(2, PHAL_CORE_ANY);
        c.pool = &pool;
        CHECK(pool.submit(chain_first, &c));
    }
    CHECK_EQ(c.count.load(), 2);
}

struct Where {
    std::atomic<int> outside{0};
    std::atomic<int> ran{0};
    const cpu_set_t* set = nullptr;
};

void where(void* user) {
    auto* w = static_cast<Where*>(user);
    const cpu_set_t now = current_affinity();
    const int cpu = sched_getcpu();
    if (!pinned_to(now, *w->set, g_start, g_start) || cpu < 0 || !CPU_ISSET(cpu, &now))
        w->outside.fetch_add(1);
    w->ran.fetch_add(1);
}

void check_pinned() {
    const anqa::CoreSets& s = anqa::core_sets();
    for (int32_t core : {PHAL_CORE_BIG, PHAL_CORE_LITTLE}) {
        Where w;
        w.set = core == PHAL_CORE_BIG ? &s.big : &s.little;
        anqa::ThreadPool pool(0, core);  // one worker per core of the class
        CHECK_EQ(pool.size(), api->cpu_count(core));
        for (int i = 0; i < 200; ++i) CHECK(pool.submit(where, &w));
        pool.wait_idle();
        CHECK_EQ(w.ran.load(), 200);
        CHECK_EQ(w.outside.load(), 0);
    }
}

void check_refused() {
    anqa::ThreadPool pool(1, PHAL_CORE_ANY);
    CHECK(!pool.submit(nullptr, nullptr));
    anqa::ThreadPool none(1, 9);  // an unknown core class: no worker starts
    CHECK_EQ(none.size(), 0u);
    std::atomic<int> count{0};
    CHECK(!none.submit(bump, &count));
    none.wait_idle();  // nothing queued: returns
}

}  // namespace

int main() {
    api = anqa_host_api();
    g_start = current_affinity();
    check_all_run();
    check_parallel();
    check_shutdown();
    check_pinned();
    check_refused();
    return check_result();
}
