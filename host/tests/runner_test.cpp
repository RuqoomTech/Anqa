// anqa_run (#38): the command line, then each fixture plugin run headless in this process, one
// after another, so every run must leave the host fully stopped for the next. Runs need Vulkan;
// without it they skip (77) unless ANQA_REQUIRE_VULKAN=1.
#include "anqa_host.h"
#include "check.h"
#include "golden.h"
#include "run.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

constexpr int kSkipped = 77;
std::string g_fixtures;  // the directory this test and its fixture plugins are built in

bool parse(std::initializer_list<const char*> args, anqa_run::Options* o, std::string* error = nullptr) {
    std::vector<char*> argv{const_cast<char*>("anqa_run")};
    for (const char* a : args) argv.push_back(const_cast<char*>(a));
    std::string ignored;
    return anqa_run::parse_args(static_cast<int>(argv.size()), argv.data(), o, error ? error : &ignored);
}

void check_parse() {
    anqa_run::Options o;
    CHECK(parse({"x.so"}, &o));
    CHECK_EQ(o.plugin, std::string("x.so"));
    CHECK(!o.headless);
    CHECK_EQ(o.frames, uint64_t{0});
    CHECK_EQ(o.width, 1280u);
    CHECK_EQ(o.height, 720u);
    CHECK(o.module.empty());
    CHECK(!o.help);

    CHECK(parse({"--headless", "--frames", "60", "--size", "640x480", "--module", "g.so", "x.so"}, &o));
    CHECK(o.headless);
    CHECK_EQ(o.frames, uint64_t{60});
    CHECK_EQ(o.width, 640u);
    CHECK_EQ(o.height, 480u);
    CHECK_EQ(o.module, std::string("g.so"));
    CHECK_EQ(o.plugin, std::string("x.so"));
    CHECK(parse({"x.so", "--frames", "18446744073709551615"}, &o));  // options after the plugin too
    CHECK_EQ(o.frames, UINT64_MAX);
    CHECK(parse({"--size", "16384x1", "x.so"}, &o));
    CHECK(parse({"--help"}, &o));
    CHECK(o.help);
    CHECK(parse({"bad", "-h"}, &o));
    CHECK(o.help);

    std::string error;
    CHECK(!parse({}, &o, &error));
    CHECK_EQ(error, std::string("no plugin given"));
    CHECK(!parse({"a.so", "b.so"}, &o, &error));
    CHECK(!parse({"--fast", "x.so"}, &o, &error));
    CHECK_EQ(error, std::string("unknown option --fast"));
    CHECK(!parse({"x.so", "--frames"}, &o, &error));
    CHECK_EQ(error, std::string("--frames needs a value"));
    CHECK(!parse({"--module", "--headless", "x.so"}, &o, &error));  // never taken as a value
    CHECK_EQ(error, std::string("--module needs a value"));
    CHECK(!parse({"--frames", "--size", "2x2", "x.so"}, &o, &error));
    CHECK_EQ(error, std::string("--frames needs a value"));
    for (const char* bad : {"0", "-1", " 5", "5x", "", "18446744073709551616"}) {
        CHECK(!parse({"--frames", bad, "x.so"}, &o));
    }
    for (const char* bad : {"640", "640x", "x480", "0x480", "640x0", "16385x1", "-1x5", "640x480x2", "640X480"}) {
        CHECK(!parse({"--size", bad, "x.so"}, &o));
    }
    CHECK(!parse({"--module", "", "x.so"}, &o));
    CHECK(parse({"--golden", "g.txt", "x.so"}, &o));
    CHECK_EQ(o.golden, std::string("g.txt"));
    CHECK(!parse({"--golden", "", "x.so"}, &o, &error));
    CHECK_EQ(error, std::string("--golden: empty path"));
    CHECK(!parse({"x.so", "--golden"}, &o, &error));
    CHECK_EQ(error, std::string("--golden needs a value"));
    CHECK(parse({"--imports", "dumps", "x.so"}, &o));
    CHECK_EQ(o.imports, std::string("dumps"));
    CHECK(!parse({"--imports", "", "x.so"}, &o, &error));
    CHECK_EQ(error, std::string("--imports: empty path"));
    CHECK(parse({"--saves", "cards", "x.so"}, &o));
    CHECK_EQ(o.saves, std::string("cards"));
    CHECK(!parse({"--saves", "", "x.so"}, &o, &error));
    CHECK_EQ(error, std::string("--saves: empty path"));
    CHECK(parse({"-", "--headless"}, &o));  // a lone "-" is a file name
    CHECK_EQ(o.plugin, std::string("-"));
}

std::string fixture(const char* variant) { return g_fixtures + "/runner_plugin_" + variant + ".so"; }

anqa_run::Options options(const std::string& plugin, uint64_t frames_limit) {
    anqa_run::Options o;
    o.headless = true;
    o.width = 320;
    o.height = 240;
    o.frames = frames_limit;
    o.plugin = plugin;
    return o;
}

int run(const char* variant, uint64_t frames_limit, uint64_t* frames, const char* module = "game.so",
        bool headless = true) {
    anqa_run::Options o = options(fixture(variant), frames_limit);
    o.headless = headless;
    o.module = module;
    return anqa_run::run(o, frames);
}

// The real test runtime (#39), its last frame compared with a golden file.
int run_runtime(uint64_t frames_limit, const std::string& golden, uint64_t* frames, bool headless = true) {
    anqa_run::Options o = options(ANQA_TEST_RUNTIME, frames_limit);
    o.headless = headless;
    o.golden = golden;
    return anqa_run::run(o, frames);
}

}  // namespace

// The program's own exit codes, before anything starts.
void check_main() {
    std::vector<char*> argv{const_cast<char*>("anqa_run")};
    CHECK_EQ(anqa_run::main(1, argv.data()), anqa_run::kExitUsage);
    argv.push_back(const_cast<char*>("--frames"));
    argv.push_back(const_cast<char*>("0"));
    CHECK_EQ(anqa_run::main(3, argv.data()), anqa_run::kExitUsage);
    argv[1] = const_cast<char*>("--help");
    CHECK_EQ(anqa_run::main(2, argv.data()), anqa_run::kExitOk);
    argv[1] = const_cast<char*>("/nonexistent/runner_plugin.so");
    CHECK_EQ(anqa_run::main(2, argv.data()), anqa_run::kExitPlugin);
}

void check_pack_id() {
    CHECK(anqa_run::pack_id_ok("ridge-racer-ntsc-u"));
    CHECK(anqa_run::pack_id_ok("a1"));
    for (const char* bad : {"", "-a", "a-", "a--b", "A", "a_b", "a.b", "../a", "a/b", "a b"})
        CHECK(!anqa_run::pack_id_ok(bad));
    CHECK(!anqa_run::pack_id_ok(std::string(65, 'a')));
}

int main() {
    check_parse();
    check_pack_id();
    check_main();
    CHECK_EQ(std::string(anqa_run::error_name(PHAL_ERR_IO)), std::string("PHAL_ERR_IO"));
    CHECK_EQ(std::string(anqa_run::error_name(-100)), std::string("unknown error"));

    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    CHECK(n > 0);
    if (n <= 0) return check_result();
    exe[n] = '\0';
    g_fixtures.assign(exe, std::strrchr(exe, '/'));

    uint64_t frames = 99;
    // A plugin that isn't there fails before the host starts anything.
    CHECK_EQ(run("missing", 1, &frames), anqa_run::kExitPlugin);
    CHECK_EQ(frames, uint64_t{0});
    // An --imports directory that isn't there: a usage error, before video starts.
    anqa_run::Options bad_imports = options(fixture("ok"), 1);
    bad_imports.imports = "/nonexistent/imports";
    CHECK_EQ(anqa_run::run(bad_imports, &frames), anqa_run::kExitUsage);
    CHECK_EQ(frames, uint64_t{0});

    const int first = run("ok", 60, &frames);
    if (first == anqa_run::kExitHost) {
        const char* env = std::getenv("ANQA_REQUIRE_VULKAN");
        const bool required = env && std::strcmp(env, "1") == 0;
        std::fprintf(stderr, "runner_test: no Vulkan device%s\n", required ? "" : "; skipped");
        if (!required) return check_result() == 0 ? kSkipped : 1;
    }
    CHECK_EQ(first, anqa_run::kExitOk);
    CHECK_EQ(frames, uint64_t{60});
    // Golden hashes only compare on lavapipe; elsewhere --golden just prints the hash.
    anqa_video_info info{};
    CHECK_EQ(anqa_host_video_start_headless(), PHAL_OK);
    CHECK_EQ(anqa_host_video_info(&info), PHAL_OK);
    anqa_host_video_stop();
    const bool lavapipe = golden::is_lavapipe(info.device_name);
    const int differs = lavapipe ? anqa_run::kExitGolden : anqa_run::kExitOk;

    CHECK_EQ(run("exit", 0, &frames), anqa_run::kExitOk);  // no limit: the game quits
    CHECK_EQ(frames, uint64_t{10});
    CHECK_EQ(run("exit", 5, &frames), anqa_run::kExitOk);  // the limit comes first
    CHECK_EQ(frames, uint64_t{5});
    CHECK_EQ(run("frame_error", 0, &frames), anqa_run::kExitPluginError);
    CHECK_EQ(frames, uint64_t{2});
    CHECK_EQ(run("bad_result", 0, &frames), anqa_run::kExitPluginError);
    CHECK_EQ(frames, uint64_t{0});
    CHECK_EQ(run("init_error", 0, &frames), anqa_run::kExitPluginError);
    CHECK_EQ(frames, uint64_t{0});
    CHECK_EQ(run("load_error", 0, &frames), anqa_run::kExitPluginError);
    CHECK_EQ(frames, uint64_t{0});
    CHECK_EQ(run("ok", 3, &frames, "other.so"), anqa_run::kExitPluginError);  // load saw the path
    CHECK_EQ(frames, uint64_t{0});
    // In a window too (SDL's offscreen driver, set by CTest).
    CHECK_EQ(run("ok", 3, &frames, "game.so", false), anqa_run::kExitOk);
    CHECK_EQ(frames, uint64_t{3});

    // The test runtime: frame 60 is the golden one, headless and in a window; frame 59, another
    // hash, a file with no hash, or a plugin that never finishes a frame fail with 6.
    const std::string good = ANQA_GOLDEN_DIR "/test_plugin.txt";
    const std::string wrong = g_fixtures + "/runner_test_wrong_golden.txt";
    if (FILE* f = std::fopen(wrong.c_str(), "w")) {
        std::fputs("# not the frame\n0123456789abcdef\n", f);
        std::fclose(f);
    }
    CHECK_EQ(run_runtime(61, good, &frames), anqa_run::kExitOk);
    CHECK_EQ(frames, uint64_t{61});
    CHECK_EQ(run_runtime(61, good, &frames, false), anqa_run::kExitOk);
    CHECK_EQ(run_runtime(60, good, &frames), differs);
    CHECK_EQ(frames, uint64_t{60});  // the frames ran; only the hash is wrong
    CHECK_EQ(run_runtime(61, wrong, &frames), differs);
    CHECK_EQ(run_runtime(1, g_fixtures + "/no_such_golden.txt", &frames), differs);
    std::remove(wrong.c_str());
    anqa_run::Options none = options(fixture("ok"), 3);  // draws nothing
    none.module = "game.so";
    none.golden = good;
    CHECK_EQ(anqa_run::run(none, &frames), anqa_run::kExitGolden);
    CHECK_EQ(frames, uint64_t{3});
    // After all that, everything still starts: each run stopped what it started.
    CHECK_EQ(run("ok", 1, &frames), anqa_run::kExitOk);
    CHECK_EQ(frames, uint64_t{1});
    // And nothing is left started: each part starts here, so none was still on.
    CHECK_EQ(anqa_host_video_start_headless(), PHAL_OK);
    // Nor did any run upset Vulkan, the test runtime's drawing included: the layer counts
    // errors since the process started.
    CHECK_EQ(anqa_host_video_info(&info), PHAL_OK);
    CHECK_EQ(info.validation_errors, uint64_t{0});
    CHECK_EQ(anqa_host_audio_start(), PHAL_OK);
    CHECK_EQ(anqa_host_input_start(), PHAL_OK);
    anqa_host_input_stop();
    anqa_host_audio_stop();
    anqa_host_video_stop();
    return check_result();
}
