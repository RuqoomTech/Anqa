// anqa_run (#38): runs one runtime plugin, in a window or headless, with the host's video,
// audio and input. A library so host_runner_test can drive it in-process, and so the Android
// app runs plugins the same way (#42); the anqa_run program itself is Linux only.
#pragma once

#include <cstdint>
#include <string>

namespace anqa_run {

// Exit codes.
constexpr int kExitOk = 0;
constexpr int kExitUsage = 2;
constexpr int kExitPlugin = 3;       // the plugin can't be opened, or its rt_plugin is bad
constexpr int kExitHost = 4;         // video can't start (no Vulkan, no display)
constexpr int kExitPluginError = 5;  // init, load or run_frame returned an error
constexpr int kExitGolden = 6;       // --golden: no frame, no readable golden file, or a different hash

struct Options {
    bool headless = false;
    uint64_t frames = 0;  // stop after this many frames; 0 = until the game or the user quits
    uint32_t width = 1280;
    uint32_t height = 720;
    std::string module;  // passed to rt_plugin.load; empty = NULL
    std::string golden;  // a tools/golden/ file to compare the last frame with; empty = none
    std::string imports;  // PHAL_ROOT_IMPORTS for the run; empty = left unset
    std::string saves;    // PHAL_ROOT_SAVES for the run; empty = left unset
    std::string plugin;
    bool help = false;
};

extern const char kUsage[];

// Fills *out from the command line (argv[0] is the program). Returns false, with *error set,
// on a bad command line; --help sets out->help and returns true.
bool parse_args(int argc, char** argv, Options* out, std::string* error);

// Runs the plugin and returns an exit code. *frames_run counts the frames that finished
// (RT_FRAME_CONTINUE or RT_FRAME_EXIT). Every host part it started is stopped again, so it
// can run more than once in one process; but a headless run sets SDL_AUDIO_DRIVER=dummy (if
// unset) for the rest of the process, so later windowed runs are silent too.
int run(const Options& options, uint64_t* frames_run);

// "PHAL_ERR_IO" and so on.
const char* error_name(int code);

// Whether `id` can name a game pack (#92): a manifest id, lowercase letters and digits in parts
// joined by single hyphens (tools/games_db). The app builds a library path from it.
bool pack_id_ok(const std::string& id);

// The whole program: parse, run, print the frame count.
int main(int argc, char** argv);

}  // namespace anqa_run
