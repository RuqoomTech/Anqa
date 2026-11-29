// phal files through the host table, on a temporary tree:
//   data/     pack.bin, sub/inner.txt, and three symlinks (to outside, to saves, to pack.bin)
//   imports/  dump.iso
//   saves/a/  saves/b/slot.sav
//   cache/    a FIFO, a file named "a\b"
//   outside.txt
// Checks reading, writing, listing, read-only roots, per-game saves, refused paths and
// symlinks, error codes, one handle shared by several threads, switching a root while
// other threads use files, and a root whose files come from a callback (ADR 0019), whole or
// zip entries (ADR 0020).
#include "anqa_host.h"
#include "check.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ANQA_HAVE_ZLIB
#include <zlib.h>  // makes the deflated entries the test reads
#endif

namespace fs = std::filesystem;

namespace {

const phal_api* api;
fs::path base;

void put_file(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

std::string get_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

int set_root(int32_t root, const char* dir) {
    return anqa_host_set_root(root, (base / dir).c_str());
}

// Reads a whole file through phal, or returns "<error N>".
std::string read_all(int32_t root, const char* path) {
    phal_file* f = nullptr;
    const int r = api->file_open(root, path, PHAL_OPEN_READ, &f);
    if (r != PHAL_OK) return "<error " + std::to_string(r) + ">";
    std::string text(static_cast<std::size_t>(api->file_size(f)), '\0');
    const int64_t n = api->file_read_at(f, 0, text.data(), text.size());
    api->file_close(f);
    if (n < 0) return "<error " + std::to_string(n) + ">";
    text.resize(static_cast<std::size_t>(n));
    return text;
}

int open_result(int32_t root, const char* path, uint32_t flags) {
    phal_file* f = reinterpret_cast<phal_file*>(&base);  // any non-NULL value
    const int r = api->file_open(root, path, flags, &f);
    if (r == PHAL_OK) api->file_close(f);
    else CHECK(f == nullptr);  // cleared on failure
    return r;
}

using Listing = std::vector<std::pair<std::string, uint32_t>>;

int list(int32_t root, const char* path, Listing* out) {
    out->clear();
    const int r = api->dir_list(root, path, [](void* user, const char* name, uint32_t is_dir) {
        static_cast<Listing*>(user)->emplace_back(name, is_dir);
        return 0;
    }, out);
    std::sort(out->begin(), out->end());
    return r;
}

bool make_tree() {
    const char* tmp = std::getenv("TMPDIR");
    std::string pattern = std::string(tmp && *tmp ? tmp : "/tmp") + "/anqa_files_XXXXXX";
    if (!mkdtemp(pattern.data())) {
        std::perror("mkdtemp");
        return false;
    }
    base = pattern;
    try {
        for (const char* dir : {"data/sub", "imports", "saves/a", "saves/b", "cache"})
            fs::create_directories(base / dir);
        put_file(base / "data/pack.bin", "PACK");
        put_file(base / "data/sub/inner.txt", "INNER");
        put_file(base / "imports/dump.iso", "DUMP");
        put_file(base / "saves/b/slot.sav", "B");
        put_file(base / "cache/a\\b", "X");
        put_file(base / "outside.txt", "SECRET");
        fs::create_symlink("../outside.txt", base / "data/link_out");
        fs::create_symlink("../saves", base / "data/dirlink");
        fs::create_symlink("pack.bin", base / "data/link_in");
        fs::create_symlink("../../outside.txt", base / "saves/a/evil");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "make_tree: %s\n", e.what());
        return false;
    }
    return mkfifo((base / "cache/pipe").c_str(), 0600) == 0;
}

void check_roots() {
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_READ), PHAL_ERR_STATE);
    Listing entries;
    CHECK_EQ(list(PHAL_ROOT_DATA, "", &entries), PHAL_ERR_STATE);
    CHECK_EQ(anqa_host_set_root(9, "/"), PHAL_ERR_INVALID);
    CHECK_EQ(set_root(PHAL_ROOT_DATA, "missing"), PHAL_ERR_NOT_FOUND);
    CHECK_EQ(set_root(PHAL_ROOT_DATA, "outside.txt"), PHAL_ERR_INVALID);
    CHECK_EQ(set_root(PHAL_ROOT_DATA, "data"), PHAL_OK);
    CHECK_EQ(set_root(PHAL_ROOT_IMPORTS, "imports"), PHAL_OK);
    CHECK_EQ(set_root(PHAL_ROOT_SAVES, "saves/a"), PHAL_OK);
    CHECK_EQ(set_root(PHAL_ROOT_CACHE, "cache"), PHAL_OK);
    CHECK_EQ(open_result(7, "x", PHAL_OPEN_READ), PHAL_ERR_INVALID);
}

void check_read_write() {
    phal_file* f = nullptr;
    CHECK_EQ(api->file_open(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_READ | PHAL_OPEN_WRITE, &f),
             PHAL_OK);
    if (!f) return;
    CHECK_EQ(api->file_write_at(f, 0, "hello world", 11), 11);
    CHECK_EQ(api->file_write_at(f, 6, "WORLD", 5), 5);
    CHECK_EQ(api->file_size(f), 11);
    char buf[64] = {};
    CHECK_EQ(api->file_read_at(f, 0, buf, sizeof buf), 11);  // fewer only at end of file
    CHECK_EQ(std::string(buf, 11), "hello WORLD");
    CHECK_EQ(api->file_read_at(f, 6, buf, 5), 5);
    CHECK_EQ(std::string(buf, 5), "WORLD");
    CHECK_EQ(api->file_read_at(f, 11, buf, 4), 0);
    CHECK_EQ(api->file_read_at(f, 100, buf, 4), 0);
    CHECK_EQ(api->file_read_at(f, 0, nullptr, 0), 0);
    CHECK_EQ(api->file_read_at(f, 0, nullptr, 4), PHAL_ERR_INVALID);
    CHECK_EQ(api->file_read_at(f, UINT64_MAX, buf, 4), PHAL_ERR_INVALID);
    CHECK_EQ(api->file_write_at(f, static_cast<uint64_t>(INT64_MAX), "x", 1), PHAL_ERR_INVALID);
    api->file_close(f);
    CHECK_EQ(get_file(base / "saves/a/slot.sav"), "hello WORLD");

    CHECK_EQ(api->file_open(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_READ, &f), PHAL_OK);
    if (f) {
        CHECK_EQ(api->file_write_at(f, 0, "x", 1), PHAL_ERR_DENIED);  // read-only handle
        api->file_close(f);
    }
    CHECK_EQ(api->file_open(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_WRITE | PHAL_OPEN_TRUNCATE, &f),
             PHAL_OK);
    if (f) {
        CHECK_EQ(api->file_size(f), 0);
        CHECK_EQ(api->file_write_at(f, 0, "saved", 5), 5);
        CHECK_EQ(api->file_read_at(f, 0, buf, 5), PHAL_ERR_DENIED);  // write-only handle
        api->file_close(f);
    }
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_TRUNCATE), PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_READ | PHAL_OPEN_TRUNCATE),
             PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "slot.sav", 0), PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_READ | 64u), PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "missing.sav", PHAL_OPEN_READ), PHAL_ERR_NOT_FOUND);
    CHECK_EQ(api->file_open(PHAL_ROOT_SAVES, "slot.sav", PHAL_OPEN_READ, nullptr),
             PHAL_ERR_INVALID);
    CHECK_EQ(api->file_size(nullptr), PHAL_ERR_INVALID);
    api->file_close(nullptr);  // no-op
}

void check_dirs() {
    CHECK_EQ(api->dir_create(PHAL_ROOT_SAVES, "deep/er/est"), PHAL_OK);  // makes parents
    CHECK_EQ(api->dir_create(PHAL_ROOT_SAVES, "deep/er/est"), PHAL_OK);  // already there
    CHECK_EQ(api->dir_create(PHAL_ROOT_SAVES, ""), PHAL_OK);             // the root
    CHECK_EQ(api->dir_create(PHAL_ROOT_SAVES, "slot.sav/x"), PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "deep/er/est/f.bin", PHAL_OPEN_WRITE), PHAL_OK);
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "deep", PHAL_OPEN_READ), PHAL_ERR_INVALID);

    Listing entries;
    CHECK_EQ(list(PHAL_ROOT_SAVES, "", &entries), PHAL_OK);
    CHECK(entries == Listing({{"deep", 1}, {"slot.sav", 0}}));  // the "evil" symlink is skipped
    CHECK_EQ(list(PHAL_ROOT_SAVES, "deep/er/est", &entries), PHAL_OK);
    CHECK(entries == Listing({{"f.bin", 0}}));
    CHECK_EQ(list(PHAL_ROOT_DATA, "", &entries), PHAL_OK);
    CHECK(entries == Listing({{"pack.bin", 0}, {"sub", 1}}));  // symlinks skipped
    CHECK_EQ(list(PHAL_ROOT_CACHE, "", &entries), PHAL_OK);
    CHECK(entries.empty());  // the FIFO is skipped, and "a\b", which no file call accepts
    CHECK_EQ(list(PHAL_ROOT_DATA, "pack.bin", &entries), PHAL_ERR_INVALID);
    CHECK_EQ(list(PHAL_ROOT_DATA, "missing", &entries), PHAL_ERR_NOT_FOUND);
    CHECK_EQ(api->dir_list(PHAL_ROOT_DATA, "", nullptr, nullptr), PHAL_ERR_INVALID);
    int calls = 0;
    CHECK_EQ(api->dir_list(PHAL_ROOT_DATA, "", [](void* user, const char*, uint32_t) {
        ++*static_cast<int*>(user);
        return 1;  // stop
    }, &calls), PHAL_OK);
    CHECK_EQ(calls, 1);

    CHECK_EQ(api->file_remove(PHAL_ROOT_SAVES, "deep/er/est/f.bin"), PHAL_OK);
    CHECK(!fs::exists(base / "saves/a/deep/er/est/f.bin"));
    CHECK_EQ(api->file_remove(PHAL_ROOT_SAVES, "deep/er/est/f.bin"), PHAL_ERR_NOT_FOUND);
    CHECK_EQ(api->file_remove(PHAL_ROOT_SAVES, "deep"), PHAL_ERR_INVALID);  // files only
}

void check_read_only() {
    CHECK_EQ(read_all(PHAL_ROOT_DATA, "pack.bin"), "PACK");
    CHECK_EQ(read_all(PHAL_ROOT_DATA, "sub/inner.txt"), "INNER");
    CHECK_EQ(read_all(PHAL_ROOT_IMPORTS, "dump.iso"), "DUMP");
    CHECK_EQ(open_result(PHAL_ROOT_DATA, "pack.bin", PHAL_OPEN_WRITE), PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_DATA, "pack.bin", PHAL_OPEN_READ | PHAL_OPEN_WRITE),
             PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "new.iso", PHAL_OPEN_WRITE), PHAL_ERR_DENIED);
    CHECK(!fs::exists(base / "imports/new.iso"));
    CHECK_EQ(api->file_remove(PHAL_ROOT_DATA, "pack.bin"), PHAL_ERR_DENIED);
    CHECK_EQ(api->file_remove(PHAL_ROOT_IMPORTS, "dump.iso"), PHAL_ERR_DENIED);
    CHECK(fs::exists(base / "data/pack.bin") && fs::exists(base / "imports/dump.iso"));
    CHECK_EQ(api->dir_create(PHAL_ROOT_DATA, "x"), PHAL_ERR_DENIED);
    CHECK_EQ(api->dir_create(PHAL_ROOT_IMPORTS, "x"), PHAL_ERR_DENIED);
    CHECK(!fs::exists(base / "data/x") && !fs::exists(base / "imports/x"));
}

void check_saves_per_game() {
    // Game A can't reach game B's saves...
    CHECK_EQ(read_all(PHAL_ROOT_SAVES, "../b/slot.sav"), "<error -3>");
    // ...and after switching to game B, A's save isn't there.
    CHECK_EQ(set_root(PHAL_ROOT_SAVES, "saves/b"), PHAL_OK);
    CHECK_EQ(read_all(PHAL_ROOT_SAVES, "slot.sav"), "B");
    Listing entries;
    CHECK_EQ(list(PHAL_ROOT_SAVES, "", &entries), PHAL_OK);
    CHECK(entries == Listing({{"slot.sav", 0}}));
    CHECK_EQ(read_all(PHAL_ROOT_SAVES, "../a/slot.sav"), "<error -3>");
    CHECK_EQ(set_root(PHAL_ROOT_SAVES, "saves/a"), PHAL_OK);
}

void check_paths() {
    struct Case {
        const char* path;
        int expected;
    };
    const Case cases[] = {
        {"../outside.txt", PHAL_ERR_DENIED},  {"sub/../../outside.txt", PHAL_ERR_DENIED},
        {"sub/..", PHAL_ERR_DENIED},          {"/etc/passwd", PHAL_ERR_DENIED},
        {"sub//../x", PHAL_ERR_DENIED},       {"", PHAL_ERR_INVALID},
        {"sub//inner.txt", PHAL_ERR_INVALID}, {"./pack.bin", PHAL_ERR_INVALID},
        {"sub/.", PHAL_ERR_INVALID},          {"sub/", PHAL_ERR_INVALID},
        {"sub\\inner.txt", PHAL_ERR_INVALID}, {nullptr, PHAL_ERR_INVALID},
    };
    for (const Case& c : cases) {
        const int got = open_result(PHAL_ROOT_DATA, c.path, PHAL_OPEN_READ);
        if (got != c.expected) std::fprintf(stderr, "path \"%s\"\n", c.path ? c.path : "NULL");
        CHECK_EQ(got, c.expected);
    }
    const std::string too_long(NAME_MAX + 1, 'a');
    CHECK_EQ(open_result(PHAL_ROOT_DATA, too_long.c_str(), PHAL_OPEN_READ), PHAL_ERR_INVALID);
    Listing entries;
    CHECK_EQ(list(PHAL_ROOT_DATA, "..", &entries), PHAL_ERR_DENIED);
    CHECK_EQ(list(PHAL_ROOT_DATA, "/", &entries), PHAL_ERR_DENIED);
    CHECK_EQ(api->dir_create(PHAL_ROOT_SAVES, "../b/new"), PHAL_ERR_DENIED);
    CHECK_EQ(api->file_remove(PHAL_ROOT_SAVES, "../b/slot.sav"), PHAL_ERR_DENIED);
    CHECK(fs::exists(base / "saves/b/slot.sav") && !fs::exists(base / "saves/b/new"));
}

void check_symlinks() {
    CHECK_EQ(open_result(PHAL_ROOT_DATA, "link_out", PHAL_OPEN_READ), PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_DATA, "link_in", PHAL_OPEN_READ), PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_DATA, "dirlink/b/slot.sav", PHAL_OPEN_READ), PHAL_ERR_DENIED);
    Listing entries;
    CHECK_EQ(list(PHAL_ROOT_DATA, "dirlink", &entries), PHAL_ERR_DENIED);
    CHECK_EQ(list(PHAL_ROOT_DATA, "dirlink/b", &entries), PHAL_ERR_DENIED);
    // Writing through a symlink in SAVES must not touch the file outside.
    CHECK_EQ(open_result(PHAL_ROOT_SAVES, "evil", PHAL_OPEN_WRITE | PHAL_OPEN_TRUNCATE),
             PHAL_ERR_DENIED);
    CHECK_EQ(get_file(base / "outside.txt"), "SECRET");
    CHECK_EQ(api->dir_create(PHAL_ROOT_SAVES, "evil/x"), PHAL_ERR_DENIED);
    CHECK_EQ(api->file_remove(PHAL_ROOT_SAVES, "evil"), PHAL_ERR_DENIED);
    CHECK(fs::is_symlink(base / "saves/a/evil"));
    // A FIFO is refused without blocking the open.
    CHECK_EQ(open_result(PHAL_ROOT_CACHE, "pipe", PHAL_OPEN_READ), PHAL_ERR_DENIED);
}

void check_threads() {
    constexpr std::size_t kSize = 1u << 20;
    std::string pattern(kSize, '\0');
    for (std::size_t i = 0; i < kSize; ++i) pattern[i] = static_cast<char>(i * 7 + i / 251);
    put_file(base / "cache/shared.bin", pattern);
    phal_file* f = nullptr;
    CHECK_EQ(api->file_open(PHAL_ROOT_CACHE, "shared.bin", PHAL_OPEN_READ, &f), PHAL_OK);
    if (!f) return;
    int mismatches[4] = {};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            std::string buf(kSize / 4, '\0');
            for (int round = 0; round < 50; ++round) {
                const uint64_t offset = ((t + round) % 4) * (kSize / 4);
                const int64_t n = api->file_read_at(f, offset, buf.data(), buf.size());
                if (n != static_cast<int64_t>(buf.size()) ||
                    std::memcmp(buf.data(), pattern.data() + offset, buf.size()) != 0)
                    ++mismatches[t];
            }
        });
    }
    for (std::thread& th : threads) th.join();
    api->file_close(f);
    for (int m : mismatches) CHECK_EQ(m, 0);
}

// Switching SAVES between two games while other threads use files: a call never sees a
// closed root fd, or one whose number was reused for another file.
void check_root_switch() {
    std::atomic<bool> stop{false};
    std::atomic<int> bad{0};
    std::atomic<int> reads{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 3; ++t) {
        threads.emplace_back([&] {
            while (!stop) {
                const std::string s = read_all(PHAL_ROOT_SAVES, "slot.sav");
                if (s != "saved" && s != "B") ++bad;  // game A's save, or game B's
                ++reads;
            }
        });
    }
    threads.emplace_back([&] {  // opens other files, so freed fd numbers get reused
        while (!stop) {
            if (read_all(PHAL_ROOT_DATA, "pack.bin") != "PACK") ++bad;
            ++reads;
        }
    });
    while (reads < 8) std::this_thread::yield();  // the readers are running
    const int before = reads;
    for (int i = 0; i < 2000; ++i)
        if (set_root(PHAL_ROOT_SAVES, i % 2 ? "saves/b" : "saves/a") != PHAL_OK) ++bad;
    const int during = reads - before;
    stop = true;
    for (std::thread& th : threads) th.join();
    CHECK_EQ(bad.load(), 0);
    CHECK(during > 0);  // the switches overlapped reads
    CHECK_EQ(set_root(PHAL_ROOT_SAVES, "saves/a"), PHAL_OK);
}

// An opener root (ADR 0019): files come from a callback's fds; phal checks paths before it
// runs, refuses fds it can't read as a regular file, and closes them.
struct OpenerLog {
    int calls = 0;
    int last_fd = -1;
    anqa_root_file entry{};  // what "entry" gives, on the fd of `entry_file`
    std::string entry_file;
};

int test_opener(void* user, const char* path, anqa_root_file* out) {
    auto* log = static_cast<OpenerLog*>(user);
    ++log->calls;
    const std::string p = path;
    int fd = PHAL_ERR_NOT_FOUND;
    if (p == "entry") {
        *out = log->entry;
        out->fd = fd = open(log->entry_file.c_str(), O_RDONLY | O_CLOEXEC);
        log->last_fd = fd;
        return fd < 0 ? PHAL_ERR_IO : PHAL_OK;
    }
    if (p == "dump.iso") fd = open((base / "imports/dump.iso").c_str(), O_RDONLY | O_CLOEXEC);
    else if (p == "sub/inner.txt") fd = open((base / "data/sub/inner.txt").c_str(), O_RDONLY | O_CLOEXEC);
    else if (p == "dir") fd = open((base / "data").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    else if (p == "wronly") fd = open((base / "cache/a\\b").c_str(), O_WRONLY | O_CLOEXEC);
    else if (p == "pipe") {
        int ends[2];
        if (pipe(ends) != 0) return PHAL_ERR_IO;
        close(ends[1]);
        fd = ends[0];
    } else if (p == "denied") fd = PHAL_ERR_DENIED;
    else if (p == "odd") fd = -100;  // not a PHAL_ERR_*
    log->last_fd = fd;
    if (fd < 0) return fd;
    *out = {fd, ANQA_FILE_WHOLE, 0, 0, 0};
    return PHAL_OK;
}

bool fd_open(int fd) { return fcntl(fd, F_GETFD) != -1; }

void check_opener() {
    OpenerLog log;
    CHECK_EQ(anqa_host_set_root_opener(PHAL_ROOT_SAVES, test_opener, &log), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_set_root_opener(PHAL_ROOT_CACHE, test_opener, &log), PHAL_ERR_INVALID);
    CHECK_EQ(anqa_host_set_root_opener(PHAL_ROOT_IMPORTS, test_opener, &log), PHAL_OK);
    CHECK_EQ(read_all(PHAL_ROOT_IMPORTS, "dump.iso"), std::string("DUMP"));
    CHECK_EQ(read_all(PHAL_ROOT_IMPORTS, "sub/inner.txt"), std::string("INNER"));
    CHECK_EQ(log.calls, 2);
    CHECK(!fd_open(log.last_fd));  // closed with the file

    for (const auto& [path, want] : {std::pair{"dir", PHAL_ERR_INVALID}, std::pair{"wronly", PHAL_ERR_DENIED},
                                     std::pair{"pipe", PHAL_ERR_DENIED}}) {
        CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, path, PHAL_OPEN_READ), want);
        CHECK(log.last_fd >= 0 && !fd_open(log.last_fd));  // refused and closed
    }
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "missing", PHAL_OPEN_READ), PHAL_ERR_NOT_FOUND);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "denied", PHAL_OPEN_READ), PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "odd", PHAL_OPEN_READ), PHAL_ERR_IO);

    // Refused before the callback runs.
    const int calls = log.calls;
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "../outside.txt", PHAL_OPEN_READ), PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "/etc/passwd", PHAL_OPEN_READ), PHAL_ERR_DENIED);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "", PHAL_OPEN_READ), PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "a//b", PHAL_OPEN_READ), PHAL_ERR_INVALID);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "dump.iso", PHAL_OPEN_WRITE), PHAL_ERR_DENIED);
    CHECK_EQ(log.calls, calls);

    Listing l;
    CHECK_EQ(list(PHAL_ROOT_IMPORTS, "", &l), PHAL_ERR_UNSUPPORTED);
    CHECK_EQ(api->dir_create(PHAL_ROOT_IMPORTS, "x"), PHAL_ERR_DENIED);
    CHECK_EQ(api->file_remove(PHAL_ROOT_IMPORTS, "dump.iso"), PHAL_ERR_DENIED);

    // Each replaces the other; a NULL opener unsets the root.
    CHECK_EQ(set_root(PHAL_ROOT_IMPORTS, "imports"), PHAL_OK);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "sub/inner.txt", PHAL_OPEN_READ), PHAL_ERR_NOT_FOUND);
    CHECK_EQ(log.calls, calls);
    CHECK_EQ(anqa_host_set_root_opener(PHAL_ROOT_IMPORTS, nullptr, &log), PHAL_OK);
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "dump.iso", PHAL_OPEN_READ), PHAL_ERR_STATE);
    CHECK_EQ(set_root(PHAL_ROOT_IMPORTS, "imports"), PHAL_OK);
    CHECK_EQ(read_all(PHAL_ROOT_IMPORTS, "dump.iso"), std::string("DUMP"));
}

// Bytes that deflate into many blocks, some runs and some noise, so seek points fall at block
// boundaries in the middle of bytes too.
std::string test_bytes(std::size_t n) {
    std::string out(n, '\0');
    uint32_t x = 12345;
    for (std::size_t i = 0; i < n; ++i) {
        x = x * 1103515245u + 12345u;
        out[i] = static_cast<char>(((i >> 12) & 1) ? (x >> 24) : (i / 97) & 0xff);
    }
    return out;
}

// Reads `size` bytes at `offset` through an open phal file, or "<error N>".
std::string read_at(phal_file* f, uint64_t offset, std::size_t size) {
    std::string text(size, '\0');
    const int64_t n = api->file_read_at(f, offset, text.data(), size);
    if (n < 0) return "<error " + std::to_string(n) + ">";
    text.resize(static_cast<std::size_t>(n));
    return text;
}

// Zip entries from an opener (ADR 0020): a stored entry is its bytes only, a deflated one reads
// right at any offset, forward and back; damaged entries are refused.
void check_zip_entries() {
    OpenerLog log;
    log.entry_file = (base / "cache/archive.zip").string();
    CHECK_EQ(anqa_host_set_root_opener(PHAL_ROOT_IMPORTS, test_opener, &log), PHAL_OK);

    const std::string plain = test_bytes(3u << 20);
    std::string packed;
#ifdef ANQA_HAVE_ZLIB
    {
        z_stream z{};
        CHECK_EQ(deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY), Z_OK);
        packed.resize(deflateBound(&z, plain.size()));
        z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(plain.data()));
        z.avail_in = static_cast<uInt>(plain.size());
        z.next_out = reinterpret_cast<Bytef*>(packed.data());
        z.avail_out = static_cast<uInt>(packed.size());
        CHECK_EQ(deflate(&z, Z_FINISH), Z_STREAM_END);
        packed.resize(z.total_out);
        deflateEnd(&z);
    }
#endif
    const std::string head = "PK-ish header";
    put_file(log.entry_file, head + "STORED" + packed + "tail");
    const uint64_t at = head.size();

    log.entry = {-1, ANQA_FILE_STORED, at, 6, 6};
    phal_file* f = nullptr;
    CHECK_EQ(api->file_open(PHAL_ROOT_IMPORTS, "entry", PHAL_OPEN_READ, &f), PHAL_OK);
    if (f) {
        CHECK_EQ(api->file_size(f), 6);
        CHECK_EQ(read_at(f, 0, 100), std::string("STORED"));
        CHECK_EQ(read_at(f, 3, 100), std::string("RED"));
        CHECK_EQ(read_at(f, 6, 10), std::string());
        CHECK_EQ(read_at(f, 1u << 20, 10), std::string());
        api->file_close(f);
    }
    CHECK(!fd_open(log.last_fd));

    // Damaged: sizes that disagree, an entry past the file's end, an unknown kind.
    const uint64_t file_size = head.size() + 6 + packed.size() + 4;
    for (const anqa_root_file& bad :
         {anqa_root_file{-1, ANQA_FILE_STORED, at, 5, 6}, anqa_root_file{-1, ANQA_FILE_STORED, file_size - 3, 6, 6},
          anqa_root_file{-1, ANQA_FILE_STORED, file_size + 1, 0, 0},
          anqa_root_file{-1, ANQA_FILE_DEFLATED, at, file_size, 100}}) {
        log.entry = bad;
        CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "entry", PHAL_OPEN_READ), PHAL_ERR_IO);
        CHECK(!fd_open(log.last_fd));
    }
    log.entry = {-1, 7, 0, 0, 0};
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "entry", PHAL_OPEN_READ), PHAL_ERR_INVALID);
    CHECK(!fd_open(log.last_fd));

    log.entry = {-1, ANQA_FILE_DEFLATED, at + 6, packed.size(), plain.size()};
#ifndef ANQA_HAVE_ZLIB
    CHECK_EQ(open_result(PHAL_ROOT_IMPORTS, "entry", PHAL_OPEN_READ), PHAL_ERR_UNSUPPORTED);
    CHECK(!fd_open(log.last_fd));
#else
    f = nullptr;
    CHECK_EQ(api->file_open(PHAL_ROOT_IMPORTS, "entry", PHAL_OPEN_READ, &f), PHAL_OK);
    if (f) {
        CHECK_EQ(api->file_size(f), static_cast<int64_t>(plain.size()));
        CHECK(read_at(f, 0, plain.size()) == plain);  // once through: seek points kept
        // Sector-sized reads out of order: back to a seek point, forward, back to the start.
        for (const uint64_t off : {2900000u, 1048577u, 2352u * 900, 0u, 3000000u, 1500000u, 1500000u + 2352u}) {
            const std::string got = read_at(f, off, 2352);
            CHECK(got == plain.substr(off, 2352));
        }
        CHECK(read_at(f, plain.size() - 10, 100) == plain.substr(plain.size() - 10));
        CHECK_EQ(read_at(f, plain.size(), 1), std::string());
        // Several threads on one handle.
        std::atomic<int> bad{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&, t] {
                for (uint64_t off = static_cast<uint64_t>(t) * 700001u; off + 4096 < plain.size(); off += 400009u)
                    if (read_at(f, off, 4096) != plain.substr(off, 4096)) ++bad;
            });
        for (auto& th : threads) th.join();
        CHECK_EQ(bad.load(), 0);
        api->file_close(f);
    }
    CHECK(!fd_open(log.last_fd));

    // Data cut short: the read fails, it doesn't return a short or wrong file.
    log.entry = {-1, ANQA_FILE_DEFLATED, at + 6, packed.size() / 2, plain.size()};
    f = nullptr;
    CHECK_EQ(api->file_open(PHAL_ROOT_IMPORTS, "entry", PHAL_OPEN_READ, &f), PHAL_OK);
    if (f) {
        std::string all(plain.size(), '\0');
        CHECK_EQ(api->file_read_at(f, 0, all.data(), all.size()), PHAL_ERR_IO);
        CHECK(read_at(f, 0, 1000) == plain.substr(0, 1000));  // still fine before the cut
        api->file_close(f);
    }
#endif
    CHECK_EQ(set_root(PHAL_ROOT_IMPORTS, "imports"), PHAL_OK);
}

// Out of file descriptors is a resource limit, reported as NO_MEMORY rather than IO.
void check_fd_limit() {
    const int next = open("/dev/null", O_RDONLY | O_CLOEXEC);  // the lowest free fd
    CHECK(next >= 0);
    if (next < 0) return;
    close(next);
    rlimit old;
    CHECK_EQ(getrlimit(RLIMIT_NOFILE, &old), 0);
    rlimit low = old;
    low.rlim_cur = static_cast<rlim_t>(next);  // every fd below `next` is in use
    CHECK_EQ(setrlimit(RLIMIT_NOFILE, &low), 0);
    const int r = open_result(PHAL_ROOT_DATA, "pack.bin", PHAL_OPEN_READ);
    CHECK_EQ(setrlimit(RLIMIT_NOFILE, &old), 0);
    CHECK_EQ(r, PHAL_ERR_NO_MEMORY);
}

}  // namespace

int main() {
    api = anqa_host_api();
    CHECK(make_tree());
    if (check_failures()) {
        std::error_code ec;
        if (!base.empty()) fs::remove_all(base, ec);
        return check_result();
    }
    check_roots();
    check_read_write();
    check_dirs();
    check_read_only();
    check_saves_per_game();
    check_paths();
    check_symlinks();
    check_threads();
    check_root_switch();
    check_opener();
    check_zip_entries();
    check_fd_limit();
    for (int32_t root = 0; root < 4; ++root) anqa_host_set_root(root, nullptr);
    CHECK_EQ(open_result(PHAL_ROOT_DATA, "pack.bin", PHAL_OPEN_READ), PHAL_ERR_STATE);
    fs::remove_all(base);
    return check_result();
}
