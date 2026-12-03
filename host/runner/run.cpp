#include "run.h"

#include "anqa_host.h"
#include "frame_stats.h"
#include "golden.h"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>
#include <vector>

namespace anqa_run {

const char kUsage[] =
    "usage: anqa_run [--headless] [--frames N] [--size WxH] [--module PATH] [--golden FILE]\n"
    "                [--imports DIR] <plugin.so>\n"
    "  --headless     no window: Vulkan without presenting, no sound, no keyboard\n"
    "  --frames N     stop after N frames (N >= 1); by default, run until the game or you quit\n"
    "  --size WxH     window size, 1 to 16384 each (default 1280x720)\n"
    "  --module PATH  the game module passed to the runtime's load\n"
    "  --golden FILE  print the last frame's hash; on lavapipe, compare it with FILE\n"
    "  --imports DIR  the imports root, where the runtime reads the user's dumps\n"
    "exit: 0 done, 2 usage, 3 bad plugin, 4 video failed to start, 5 plugin error,\n"
    "      6 golden hash differs (or no frame, or FILE unreadable)\n";

namespace {

constexpr uint64_t kMaxSide = 16384;

// Digits only: strtoull alone would take "-1", " 5" and "5x".
bool parse_u64(const char* s, uint64_t* out) {
    if (!*s) return false;
    for (const char* c = s; *c; ++c) {
        if (*c < '0' || *c > '9') return false;
    }
    errno = 0;
    *out = std::strtoull(s, nullptr, 10);
    return errno == 0;
}

bool parse_side(const std::string& s, uint32_t* out) {
    uint64_t v = 0;
    if (!parse_u64(s.c_str(), &v) || v == 0 || v > kMaxSide) return false;
    *out = static_cast<uint32_t>(v);
    return true;
}

// Through phal log, which is stderr on Linux and logcat on Android (an app's stderr goes nowhere).
void log(int32_t level, const char* line) { anqa_host_api()->log(level, line); }

void fail(const char* what, int code) {
    char line[512];
    std::snprintf(line, sizeof line, "anqa_run: %s: %s", what, error_name(code));
    log(PHAL_LOG_ERROR, line);
}

// The device, and how video is going: frames, presents, validation errors (#41, #42).
void log_video(const char* what, uint64_t frames) {
    anqa_video_info info{};
    if (anqa_host_video_info(&info) != PHAL_OK) return;
    char line[512];
    std::snprintf(line, sizeof line,
                  "anqa_run: %s: %" PRIu64 " frames, %" PRIu64 " presented, window %ux%u, validation %s, %" PRIu64
                  " errors",
                  what, frames, info.presents, info.window_width, info.window_height, info.validation ? "on" : "off",
                  info.validation_errors);
    log(info.validation_errors ? PHAL_LOG_ERROR : PHAL_LOG_INFO, line);
}

// Frame times (#43): each pass of the loop, from one frame's end to the next. Logged every
// 10 s, for those 10 s and since the start (on Android the process is often killed without a
// last line), and shown in the window's corner once a second.
struct Pace {
    FrameStats recent;
    FrameStats total;
    uint64_t period_ns = 0;  // the display's, refreshed with every log
    uint64_t last = 0;
    uint64_t logged = 0;
    uint64_t shown = 0;
    uint64_t shown_frames = 0;
};

constexpr uint64_t kSecond = 1'000'000'000;

void log_frames(const char* what, const FrameStats& s) {
    char line[256];
    std::snprintf(line, sizeof line,
                  "anqa_run: frame times, %s: %" PRIu64 " frames, p50 %.2f ms, p99 %.2f ms, max %.2f ms, %" PRIu64
                  " missed",
                  what, s.count, s.percentile_ns(50) / 1e6, s.percentile_ns(99) / 1e6, s.max_ns / 1e6, s.missed);
    log(PHAL_LOG_INFO, line);
}

uint64_t display_period() {
    anqa_video_info info{};
    anqa_host_video_info(&info);
    return refresh_period_ns(info.refresh_mhz);
}

void pace_frame(Pace* p, uint64_t frames, bool window) {
    const uint64_t now = anqa_host_api()->time_ns();
    p->recent.add(now - p->last, p->period_ns);
    p->total.add(now - p->last, p->period_ns);
    p->last = now;
    if (now - p->logged >= 10 * kSecond) {
        log_frames("last 10 s", p->recent);
        log_frames("since start", p->total);
        log_video("running", frames);
        p->recent = FrameStats{};
        p->logged = now;
        p->period_ns = display_period();
    }
    if (window && now - p->shown >= kSecond) {
        const uint64_t fps = std::min<uint64_t>(9999, (frames - p->shown_frames) * kSecond / (now - p->shown));
        char text[32];
        std::snprintf(text, sizeof text, "%" PRIu64 " FPS P99 %.1f", fps,
                      std::min(9999.9, p->recent.percentile_ns(99) / 1e6));
        anqa_host_video_overlay(text);
        p->shown = now;
        p->shown_frames = frames;
    }
}

int frames_loop(const rt_plugin* rt, uint64_t limit, bool window, uint64_t* frames, Pace* pace) {
    pace->period_ns = display_period();
    pace->last = pace->logged = pace->shown = anqa_host_api()->time_ns();
    while (limit == 0 || *frames < limit) {
        // PHAL_ERR_STATE (headless, no gamepad support): no events to take, nothing to stop for.
        if (anqa_host_pump() == 1) return kExitOk;  // the user quit
        const int r = rt->run_frame();
        if (r < 0) {
            fail("run_frame", r);
            return kExitPluginError;
        }
        if (r > RT_FRAME_EXIT) {
            char line[64];
            std::snprintf(line, sizeof line, "anqa_run: run_frame: unknown result %d", r);
            log(PHAL_LOG_ERROR, line);
            return kExitPluginError;
        }
        pace_frame(pace, ++*frames, window);
        if (r == RT_FRAME_EXIT) return kExitOk;
    }
    return kExitOk;
}

// --golden: hashes the last finished frame and, on lavapipe (the only driver golden files are
// recorded on, ADR 0008), compares it with the file.
int check_golden(const std::string& path) {
    anqa_video_info info{};
    if (anqa_host_video_info(&info) != PHAL_OK || info.frame_width == 0) {
        std::fprintf(stderr, "anqa_run: --golden: the plugin finished no frame\n");
        return kExitGolden;
    }
    std::vector<unsigned char> pixels(std::size_t{info.frame_width} * info.frame_height * 4);
    const int r = anqa_host_video_read_frame(pixels.data(), pixels.size());
    if (r != PHAL_OK) {
        fail("--golden: read_frame", r);
        return kExitGolden;
    }
    const uint64_t hash = golden::fnv1a64(pixels.data(), pixels.size());
    std::printf("anqa_run: frame hash %016" PRIx64 " (%ux%u)\n", hash, info.frame_width, info.frame_height);
    if (!golden::is_lavapipe(info.device_name)) {
        std::printf("anqa_run: %s is not lavapipe: golden hash not compared (ADR 0008)\n", info.device_name);
        return kExitOk;
    }
    uint64_t want = 0;
    if (!golden::read(path.c_str(), &want)) {
        std::fprintf(stderr, "anqa_run: --golden: no hash in %s\n", path.c_str());
        return kExitGolden;
    }
    if (hash != want) {
        std::fprintf(stderr, "anqa_run: frame hash %016" PRIx64 " differs from %016" PRIx64 " in %s\n", hash, want,
                     path.c_str());
        return kExitGolden;
    }
    return kExitOk;
}

}  // namespace

bool pack_id_ok(const std::string& id) {
    if (id.empty() || id.size() > 64 || id.front() == '-' || id.back() == '-') return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const char ch = id[i];
        const bool part = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        if (!part && !(ch == '-' && id[i - 1] != '-')) return false;
    }
    return true;
}

const char* error_name(int code) {
    switch (code) {
    case PHAL_OK: return "PHAL_OK";
    case PHAL_ERR_INVALID: return "PHAL_ERR_INVALID";
    case PHAL_ERR_NOT_FOUND: return "PHAL_ERR_NOT_FOUND";
    case PHAL_ERR_DENIED: return "PHAL_ERR_DENIED";
    case PHAL_ERR_IO: return "PHAL_ERR_IO";
    case PHAL_ERR_NO_MEMORY: return "PHAL_ERR_NO_MEMORY";
    case PHAL_ERR_UNSUPPORTED: return "PHAL_ERR_UNSUPPORTED";
    case PHAL_ERR_STATE: return "PHAL_ERR_STATE";
    case PHAL_ERR_DEVICE_LOST: return "PHAL_ERR_DEVICE_LOST";
    default: return "unknown error";
    }
}

bool parse_args(int argc, char** argv, Options* out, std::string* error) {
    *out = Options{};
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        // The next argument, unless it's missing or another option ("--module --headless").
        const bool has_value = i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0;
        if (arg == "--help" || arg == "-h") {
            out->help = true;
            return true;
        } else if (arg == "--headless") {
            out->headless = true;
        } else if (arg == "--frames" || arg == "--size" || arg == "--module" || arg == "--golden" ||
                   arg == "--imports" || arg == "--saves") {
            if (!has_value) {
                *error = arg + " needs a value";
                return false;
            }
            const std::string value = argv[++i];
            if (arg == "--frames") {
                if (!parse_u64(value.c_str(), &out->frames) || out->frames == 0) {
                    *error = "--frames: not a whole number >= 1: " + value;
                    return false;
                }
            } else if (arg == "--size") {
                const size_t x = value.find('x');
                if (x == std::string::npos || !parse_side(value.substr(0, x), &out->width) ||
                    !parse_side(value.substr(x + 1), &out->height)) {
                    *error = "--size: not WxH with each 1 to 16384: " + value;
                    return false;
                }
            } else {
                if (value.empty()) {
                    *error = arg + ": empty path";
                    return false;
                }
                (arg == "--module" ? out->module : arg == "--golden" ? out->golden : arg == "--imports" ? out->imports
                                                                                     : out->saves) = value;
            }
        } else if (arg.size() > 1 && arg[0] == '-') {
            *error = "unknown option " + arg;
            return false;
        } else if (!out->plugin.empty()) {
            *error = "more than one plugin: " + arg;
            return false;
        } else {
            out->plugin = arg;
        }
    }
    if (out->plugin.empty()) {
        *error = "no plugin given";
        return false;
    }
    return true;
}

int run(const Options& o, uint64_t* frames_run) {
    uint64_t frames = 0;
    if (frames_run) *frames_run = 0;
    anqa_plugin* plugin = nullptr;
    int r = anqa_plugin_open(o.plugin.c_str(), &plugin, nullptr, 0);  // the loader logs why
    if (r != PHAL_OK) {
        fail("can't open the plugin", r);
        return kExitPlugin;
    }
    const rt_plugin* rt = anqa_plugin_get(plugin);
    // Unset again on every return, after the plugin is done with them.
    struct UnsetRoots {
        bool imports = false, saves = false;
        ~UnsetRoots() {
            if (imports) anqa_host_set_root(PHAL_ROOT_IMPORTS, nullptr);
            if (saves) anqa_host_set_root(PHAL_ROOT_SAVES, nullptr);
        }
    } unset_roots;
    for (const auto& [root, dir, name, set] : {std::tuple{PHAL_ROOT_IMPORTS, &o.imports, "--imports", &unset_roots.imports},
                                               std::tuple{PHAL_ROOT_SAVES, &o.saves, "--saves", &unset_roots.saves}}) {
        if (dir->empty()) continue;
        r = anqa_host_set_root(root, dir->c_str());
        if (r != PHAL_OK) {
            fail(name, r);
            anqa_plugin_close(plugin);
            return kExitUsage;
        }
        *set = true;
    }

    // Headless means no sound too, unless the caller picked a driver.
    if (o.headless) setenv("SDL_AUDIO_DRIVER", "dummy", 0);
    r = o.headless ? anqa_host_video_start_headless() : anqa_host_video_start_window("Anqa", o.width, o.height);
    if (r != PHAL_OK) {
        fail("video", r);
        anqa_plugin_close(plugin);
        return kExitHost;
    }
    anqa_video_info info{};
    anqa_host_video_info(&info);
    char line[512];
    std::snprintf(line, sizeof line, "anqa_run: %s, Vulkan %u.%u.%u", info.device_name,
                  VK_API_VERSION_MAJOR(info.api_version), VK_API_VERSION_MINOR(info.api_version),
                  VK_API_VERSION_PATCH(info.api_version));
    log(PHAL_LOG_INFO, line);
    // A game runs without sound or pads; it just gets PHAL_ERR_STATE from them.
    r = anqa_host_audio_start();
    if (r != PHAL_OK) fail("audio (running without sound)", r);
    r = anqa_host_input_start();
    if (r != PHAL_OK) fail("input (running without pads)", r);

    int code = kExitOk;
    r = rt->init(anqa_host_api());
    if (r != PHAL_OK) {
        fail("init", r);
        code = kExitPluginError;
    } else {
        // shortcut: no manifest file yet, only the platform; read the pack's manifest once packs exist.
        rt_manifest manifest{};
        manifest.size = sizeof manifest;
        manifest.platform = rt->platform_id;
        manifest.id = "";
        manifest.title = "";
        manifest.toml = "";
        r = rt->load(&manifest, o.module.empty() ? nullptr : o.module.c_str());
        if (r != PHAL_OK) {
            fail("load", r);
            code = kExitPluginError;
        } else {
            Pace pace;
            code = frames_loop(rt, o.frames, !o.headless, &frames, &pace);
            log_frames("since start", pace.total);
            log_video("done", frames);
            if (code == kExitOk && !o.golden.empty()) code = check_golden(o.golden);
        }
        rt->shutdown();  // after a good init, even if load failed: host is valid until then
    }

    anqa_host_input_stop();
    anqa_host_audio_stop();
    anqa_host_video_stop();
    anqa_plugin_close(plugin);
    if (frames_run) *frames_run = frames;
    return code;
}

int main(int argc, char** argv) {
    Options o;
    std::string error;
    if (!parse_args(argc, argv, &o, &error)) {
        std::fprintf(stderr, "anqa_run: %s\n%s", error.c_str(), kUsage);
        return kExitUsage;
    }
    if (o.help) {
        std::fputs(kUsage, stdout);
        return kExitOk;
    }
    uint64_t frames = 0;
    const int code = run(o, &frames);
    std::printf("anqa_run: %" PRIu64 " frames\n", frames);
    return code;
}

}  // namespace anqa_run
