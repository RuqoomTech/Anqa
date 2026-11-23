// phal threads: the sysfs CPU-list parser and core classes on fixture directories, argument
// errors, create and join on every core class, thread names, pinning (sched_getcpu reports
// the pinned CPU), and joining from the thread itself.
#include "anqa_host.h"
#include "check.h"
#include "host_internal.h"

#include <atomic>
#include <cstring>
#include <string>

#include <pthread.h>
#include <sched.h>

namespace {

const phal_api* api;
cpu_set_t g_start;  // the test's affinity before anything pinned it

std::string cpus(const cpu_set_t& set) {  // "0,1,6" for messages and comparisons
    std::string s;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (!CPU_ISSET(cpu, &set)) continue;
        if (!s.empty()) s += ',';
        s += std::to_string(cpu);
    }
    return s;
}

cpu_set_t make_set(std::initializer_list<int> list) {
    cpu_set_t s;
    CPU_ZERO(&s);
    for (int cpu : list) CPU_SET(cpu, &s);
    return s;
}

cpu_set_t current_affinity() {
    cpu_set_t s;
    CPU_ZERO(&s);
    sched_getaffinity(0, sizeof s, &s);
    return s;
}

std::string list(const char* text) {  // parse_cpu_list result, or "error"
    cpu_set_t s;
    return anqa::parse_cpu_list(text, &s) ? cpus(s) : "error";
}

void check_parse() {
    CHECK_EQ(list("0"), "0");
    CHECK_EQ(list("0-3\n"), "0,1,2,3");
    CHECK_EQ(list("0-3,6-7\n"), "0,1,2,3,6,7");
    CHECK_EQ(list("5,1-2"), "1,2,5");
    CHECK_EQ(list("2-2\r\n"), "2");  // CRLF from a Windows checkout of the fixtures
    for (const char* bad : {"", "\n", "3-1", "a", "1,", ",1", "1-", "-1", "1 2", "0-99999", "1--2"})
        CHECK_EQ(list(bad), "error");
}

struct Classes {
    std::string all, big, little;
};

Classes classify(const char* fixture, const cpu_set_t& fallback) {
    const std::string dir = std::string(ANQA_SYSFS_FIXTURES) + "/" + fixture;
    const anqa::CoreSets s = anqa::classify_cores(dir.c_str(), fallback);
    return {cpus(s.all), cpus(s.big), cpus(s.little)};
}

void check_classes(const char* fixture, const cpu_set_t& fallback, const char* all,
                   const char* big, const char* little) {
    const Classes c = classify(fixture, fallback);
    if (c.all != all || c.big != big || c.little != little)
        std::fprintf(stderr, "fixture %s: all %s big %s little %s\n", fixture, c.all.c_str(),
                     c.big.c_str(), c.little.c_str());
    CHECK_EQ(c.all, all);
    CHECK_EQ(c.big, big);
    CHECK_EQ(c.little, little);
}

void check_classify() {
    const cpu_set_t any = make_set({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15});
    check_classes("two_tier", any, "0,1,2,3,4,5,6,7", "6,7", "0,1,2,3,4,5");
    check_classes("three_tier", any, "0,1,2,3,4,5,6,7", "4,5,6,7", "0,1,2,3");  // mid counts as big
    check_classes("uniform", any, "0,1,2,3", "0,1,2,3", "0,1,2,3");
    check_classes("no_cpufreq", any, "0,1,2,3", "0,1,2,3", "0,1,2,3");
    check_classes("partial", any, "0,1,2,3", "2", "0,1");  // cpu3's speed unknown: neither
    check_classes("offline", any, "0,1,2,3,6,7", "6,7", "0,1,2,3");  // offline cpu4 ignored
    // The fallback only stands in for an unreadable online list.
    check_classes("garbled", make_set({0, 1}), "0,1", "0,1", "0,1");  // one speed known
    check_classes("missing", make_set({0, 1}), "0,1", "0,1", "0,1");  // no such directory
    // The classes are the device's, whatever this thread may use now (Android's cpuset
    // follows the app's state; the kernel limits each pin instead).
    check_classes("two_tier", make_set({0, 1}), "0,1,2,3,4,5,6,7", "6,7", "0,1,2,3,4,5");
}

// ---- Real threads ----
struct Seen {
    cpu_set_t mask{};
    int cpu = -1;
    char name[32] = "";
};

void record(void* user) {
    auto* s = static_cast<Seen*>(user);
    s->mask = current_affinity();
    s->cpu = sched_getcpu();
    pthread_getname_np(pthread_self(), s->name, sizeof s->name);
}

void check_errors() {
    static char sentinel;
    phal_thread* t = reinterpret_cast<phal_thread*>(&sentinel);
    CHECK_EQ(api->thread_create(record, nullptr, "t", PHAL_CORE_ANY, nullptr), PHAL_ERR_INVALID);
    CHECK_EQ(api->thread_create(nullptr, nullptr, "t", PHAL_CORE_ANY, &t), PHAL_ERR_INVALID);
    CHECK(t == nullptr);
    t = reinterpret_cast<phal_thread*>(&sentinel);
    CHECK_EQ(api->thread_create(record, nullptr, "t", 3, &t), PHAL_ERR_INVALID);
    CHECK(t == nullptr);
    CHECK_EQ(api->thread_create(record, nullptr, "t", -1, &t), PHAL_ERR_INVALID);
    CHECK_EQ(api->thread_join(nullptr), PHAL_ERR_INVALID);
    CHECK_EQ(api->thread_pin_current(7), PHAL_ERR_INVALID);
    CHECK_EQ(api->cpu_count(3), 0u);
}

void check_counts() {
    const anqa::CoreSets& s = anqa::core_sets();
    CHECK_EQ(api->cpu_count(PHAL_CORE_ANY), static_cast<uint32_t>(CPU_COUNT(&s.all)));
    CHECK_EQ(api->cpu_count(PHAL_CORE_BIG), static_cast<uint32_t>(CPU_COUNT(&s.big)));
    CHECK_EQ(api->cpu_count(PHAL_CORE_LITTLE), static_cast<uint32_t>(CPU_COUNT(&s.little)));
    CHECK(api->cpu_count(PHAL_CORE_BIG) >= 1);
    CHECK(api->cpu_count(PHAL_CORE_LITTLE) >= 1);
    // Every class lies inside `all`.
    for (const cpu_set_t* part : {&s.big, &s.little}) {
        cpu_set_t inside;
        CPU_AND(&inside, part, &s.all);
        CHECK(CPU_EQUAL(&inside, part));
    }
}

// Pinned to a class: inside it, and covering every CPU of it this test could use at start.
// The kernel may trim a pin to the process's cpuset, so the rest of the class may be missing.
bool pinned_to(const cpu_set_t& now, const cpu_set_t& cls) {
    cpu_set_t t;
    CPU_AND(&t, &now, &cls);
    if (CPU_COUNT(&now) == 0 || !CPU_EQUAL(&t, &now)) {
        std::fprintf(stderr, "affinity %s is not inside %s\n", cpus(now).c_str(), cpus(cls).c_str());
        return false;
    }
    cpu_set_t usable, covered;
    CPU_AND(&usable, &cls, &g_start);
    CPU_AND(&covered, &usable, &now);
    if (!CPU_EQUAL(&covered, &usable)) {
        std::fprintf(stderr, "affinity %s misses part of %s\n", cpus(now).c_str(), cpus(usable).c_str());
        return false;
    }
    return true;
}

int first_cpu(const cpu_set_t& set) {
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu)
        if (CPU_ISSET(cpu, &set)) return cpu;
    return -1;
}

void check_create_join() {
    const anqa::CoreSets& s = anqa::core_sets();
    const struct {
        int32_t core;
        const cpu_set_t* set;
    } kinds[] = {{PHAL_CORE_ANY, &s.all}, {PHAL_CORE_BIG, &s.big}, {PHAL_CORE_LITTLE, &s.little}};
    for (const auto& k : kinds) {
        Seen seen;
        phal_thread* t = nullptr;
        CHECK_EQ(api->thread_create(record, &seen, "worker", k.core, &t), PHAL_OK);
        if (!t) continue;
        CHECK_EQ(api->thread_join(t), PHAL_OK);
        CHECK(pinned_to(seen.mask, *k.set));
        CHECK(seen.cpu >= 0 && CPU_ISSET(seen.cpu, k.set));
        CHECK_EQ(std::string(seen.name), "worker");
    }
    // ANY means every core, even when the creator is pinned narrower.
    CHECK_EQ(anqa::pin_current_to(make_set({first_cpu(g_start)})), 0);
    Seen wide;
    phal_thread* t = nullptr;
    CHECK_EQ(api->thread_create(record, &wide, nullptr, PHAL_CORE_ANY, &t), PHAL_OK);
    if (t) CHECK_EQ(api->thread_join(t), PHAL_OK);
    CHECK(pinned_to(wide.mask, s.all));
    anqa::pin_current_to(g_start);
}

void check_names() {
    const char* names[][2] = {
        {"a-very-long-thread-name", "a-very-long-thr"},          // cut to 15 bytes
        {"abcdefghijklmn\xC3\xA9", "abcdefghijklmn"},            // not inside the 2-byte e-acute
        {"abcdefghijkl\xE2\x82\xAC", "abcdefghijkl\xE2\x82\xAC"},    // exactly 15 bytes: kept
        {"", ""},
    };
    for (const auto& n : names) {
        Seen seen;
        phal_thread* t = nullptr;
        CHECK_EQ(api->thread_create(record, &seen, n[0], PHAL_CORE_ANY, &t), PHAL_OK);
        if (t) CHECK_EQ(api->thread_join(t), PHAL_OK);
        if (n[1][0]) CHECK_EQ(std::string(seen.name), n[1]);
    }
}

void check_pinning() {
    // Pin to each CPU the test could use at start: the thread must then run on exactly that one.
    const anqa::CoreSets& s = anqa::core_sets();
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (!CPU_ISSET(cpu, &g_start)) continue;
        CHECK_EQ(anqa::pin_current_to(make_set({cpu})), 0);
        CHECK_EQ(sched_getcpu(), cpu);
    }
    for (int32_t core : {PHAL_CORE_BIG, PHAL_CORE_LITTLE, PHAL_CORE_ANY}) {
        CHECK_EQ(api->thread_pin_current(core), PHAL_OK);
        const cpu_set_t& want = core == PHAL_CORE_BIG ? s.big : core == PHAL_CORE_LITTLE ? s.little : s.all;
        CHECK(pinned_to(current_affinity(), want));
        const int cpu = sched_getcpu();
        CHECK(cpu >= 0 && CPU_ISSET(cpu, &want));
    }
    anqa::pin_current_to(g_start);
}

// A thread that tries to join itself gets STATE and isn't freed; the creator joins it.
std::atomic<phal_thread*> g_self{nullptr};
std::atomic<int> g_self_join{1};

void joins_itself(void*) {
    phal_thread* me = nullptr;
    while (!(me = g_self.load())) sched_yield();
    g_self_join = api->thread_join(me);
}

void check_join_self() {
    phal_thread* t = nullptr;
    CHECK_EQ(api->thread_create(joins_itself, nullptr, "self", PHAL_CORE_ANY, &t), PHAL_OK);
    if (!t) return;
    g_self = t;
    CHECK_EQ(api->thread_join(t), PHAL_OK);
    CHECK_EQ(g_self_join.load(), PHAL_ERR_STATE);
}

void bump(void* user) { static_cast<std::atomic<int>*>(user)->fetch_add(1); }

void check_many() {
    std::atomic<int> count{0};
    phal_thread* threads[32] = {};
    for (phal_thread*& t : threads)
        CHECK_EQ(api->thread_create(bump, &count, "many", PHAL_CORE_ANY, &t), PHAL_OK);
    for (phal_thread* t : threads)
        if (t) CHECK_EQ(api->thread_join(t), PHAL_OK);
    CHECK_EQ(count.load(), 32);
}

}  // namespace

int main() {
    api = anqa_host_api();
    g_start = current_affinity();
    check_parse();
    check_classify();
    check_errors();
    check_counts();
    check_create_join();
    check_names();
    check_pinning();
    check_join_self();
    check_many();
    return check_result();
}
