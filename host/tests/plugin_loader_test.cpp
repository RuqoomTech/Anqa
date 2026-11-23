// The runtime plugin loader: a good plugin copied to a temp directory loads by absolute,
// relative and bare path and runs its whole lifecycle; wrong ABI, missing symbol, NULL
// table, unresolved symbol, and a missing, unreadable or non-library file are refused with clear
// messages, and nothing stays loaded after a refusal.
#include "anqa_host.h"
#include "check.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

std::string g_dir;       // a fresh temp directory
std::string g_fixtures;  // the directory of this test, where the fixture plugins are built

#ifdef __ANDROID__
constexpr const char* kLibc = "libc.so";  // a library on the system's search path
constexpr const char* kTmp = "/data/local/tmp";  // Android has no /tmp; adb's shell can write here
#else
constexpr const char* kLibc = "libc.so.6";
constexpr const char* kTmp = "/tmp";
#endif

std::string fixture(const char* variant) { return g_fixtures + "/loader_plugin_" + variant + ".so"; }

bool copy_file(const char* from, const std::string& to) {
    FILE* in = std::fopen(from, "rb");
    FILE* out = in ? std::fopen(to.c_str(), "wb") : nullptr;
    bool ok = in && out;
    char buf[65536];
    for (std::size_t n; ok && (n = std::fread(buf, 1, sizeof buf, in)) > 0;)
        ok = std::fwrite(buf, 1, n, out) == n;
    if (in) std::fclose(in);
    if (out) ok = std::fclose(out) == 0 && ok;
    return ok;
}

bool loaded(const std::string& path) {  // is this file mapped in the process now?
    void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_NOLOAD);
    if (h) dlclose(h);
    return h != nullptr;
}

struct Opened {
    int rc;
    anqa_plugin* p;
    std::string err;
};

Opened open(const char* path) {
    static char sentinel;  // *out must be cleared even on failure
    anqa_plugin* p = reinterpret_cast<anqa_plugin*>(&sentinel);
    char err[512] = "untouched";
    const int rc = anqa_plugin_open(path, &p, err, sizeof err);
    return {rc, p, err};
}

bool has(const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return true;
    std::fprintf(stderr, "message \"%s\" lacks \"%s\"\n", text.c_str(), part.c_str());
    return false;
}

void check_lifecycle(const rt_plugin* rt) {
    CHECK_EQ(rt->platform_id, "test");
    CHECK_EQ(rt->init(anqa_host_api()), PHAL_OK);
    const rt_manifest manifest = {sizeof manifest, 1, "loader-test", "test", "Loader test", ""};
    CHECK_EQ(rt->load(&manifest, nullptr), PHAL_OK);
    CHECK_EQ(rt->run_frame(), RT_FRAME_CONTINUE);
    CHECK_EQ(rt->run_frame(), RT_FRAME_EXIT);
    std::size_t size = 0;
    CHECK_EQ(rt->save_state(nullptr, &size), PHAL_OK);
    char state[16];
    size = sizeof state;
    CHECK_EQ(rt->save_state(state, &size), PHAL_OK);
    CHECK_EQ(rt->load_state(state, size), PHAL_OK);
    rt->shutdown();
}

void check_good() {
    // Copied under a new name, as a downloaded or generated runtime would be.
    const std::string copy = g_dir + "/runtime.so";
    CHECK(copy_file(fixture("good").c_str(), copy));
    Opened o = open(copy.c_str());
    CHECK_EQ(o.rc, PHAL_OK);
    CHECK_EQ(o.err, "");
    if (o.rc == PHAL_OK) {
        CHECK(anqa_plugin_get(o.p) != nullptr);
        if (anqa_plugin_get(o.p)) check_lifecycle(anqa_plugin_get(o.p));
        anqa_plugin_close(o.p);
    }
    CHECK(!loaded(copy));  // closing unloads it

    // A relative path, and a bare name: both mean files from the current directory.
    char cwd[4096];
    CHECK(getcwd(cwd, sizeof cwd) != nullptr);
    CHECK_EQ(chdir(g_dir.c_str()), 0);
    for (const char* path : {"./runtime.so", "runtime.so"}) {
        o = open(path);
        CHECK_EQ(o.rc, PHAL_OK);
        if (o.rc == PHAL_OK) CHECK_EQ(anqa_plugin_get(o.p)->platform_id, "test");
        anqa_plugin_close(o.p);
    }
    // A bare name never reaches the system's library paths, even for a real library there.
    o = open(kLibc);
    CHECK_EQ(o.rc, PHAL_ERR_NOT_FOUND);
    CHECK(o.p == nullptr);
    CHECK(has(o.err, std::string("plugin ") + kLibc + ": no such file"));
    CHECK_EQ(chdir(cwd), 0);
}

void check_refused(const char* path, int code, const char* reason) {
    const Opened o = open(path);
    CHECK_EQ(o.rc, code);
    CHECK(o.p == nullptr);
    CHECK(has(o.err, std::string("plugin ") + path + ": "));
    CHECK(has(o.err, reason));
    CHECK(!loaded(path));  // a refused library is unloaded again
}

void check_refusals() {
    check_refused(fixture("wrong_abi").c_str(), PHAL_ERR_UNSUPPORTED,
                  "built for ABI version 2, this host is version 1");
    check_refused(fixture("no_symbol").c_str(), PHAL_ERR_INVALID, "no rt_get_plugin symbol");
    check_refused(fixture("null").c_str(), PHAL_ERR_INVALID, "rt_get_plugin returned NULL");
    check_refused(fixture("unresolved").c_str(), PHAL_ERR_INVALID, "anqa_loader_missing_function");
    const std::string missing = g_dir + "/missing.so";
    check_refused(missing.c_str(), PHAL_ERR_NOT_FOUND, "no such file");
    const std::string text = g_dir + "/text.so";
    FILE* f = std::fopen(text.c_str(), "w");
    CHECK(f != nullptr);
    if (f) {
        std::fputs("not a library\n", f);
        std::fclose(f);
    }
    check_refused(text.c_str(), PHAL_ERR_INVALID, text.c_str());  // dlerror names the file
    // A file it may not read (root reads anything, so only as another user).
    const std::string locked = g_dir + "/locked.so";
    if (geteuid() != 0 && copy_file(fixture("good").c_str(), locked) && chmod(locked.c_str(), 0) == 0)
        check_refused(locked.c_str(), PHAL_ERR_IO, "can't read it: Permission denied");
}

void check_arguments() {
    anqa_plugin* p = nullptr;
    char err[512];
    CHECK_EQ(anqa_plugin_open(fixture("good").c_str(), nullptr, err, sizeof err), PHAL_ERR_INVALID);
    CHECK(has(err, "no output pointer"));
    CHECK_EQ(anqa_plugin_open(nullptr, &p, err, sizeof err), PHAL_ERR_INVALID);
    CHECK(has(err, "plugin (none): no path"));
    CHECK_EQ(anqa_plugin_open("", &p, nullptr, 0), PHAL_ERR_INVALID);  // no buffer: fine
    CHECK(p == nullptr);
    // A small buffer gets the start of the message, terminated.
    char small[12];
    CHECK_EQ(anqa_plugin_open(fixture("null").c_str(), &p, small, sizeof small), PHAL_ERR_INVALID);
    CHECK_EQ(std::string(small), ("plugin " + fixture("null")).substr(0, sizeof small - 1));
    anqa_plugin_close(nullptr);
    CHECK(anqa_plugin_get(nullptr) == nullptr);
}

}  // namespace

int main() {
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    CHECK(n > 0);
    if (n <= 0) return check_result();
    exe[n] = '\0';
    g_fixtures.assign(exe, std::strrchr(exe, '/'));
    const char* base = std::getenv("TMPDIR");
    if (!base || !*base) base = kTmp;
    std::string tmpl = std::string(base) + "/anqa_loader_XXXXXX";
    const char* dir = mkdtemp(tmpl.data());
    CHECK(dir != nullptr);
    if (!dir) return check_result();
    g_dir = dir;
    check_good();
    check_refusals();
    check_arguments();
    for (const char* name : {"/runtime.so", "/text.so", "/locked.so"}) std::remove((g_dir + name).c_str());
    rmdir(g_dir.c_str());
    return check_result();
}
