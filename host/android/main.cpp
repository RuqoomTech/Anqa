// The Android app's native entry (#40, #41, #42, #83): SDL's Java side (SDLActivity) loads
// libSDL3.so and then libanqa_host.so, and runs SDL_main on its own thread. It runs a runtime
// packaged next to this library (libanqa_runtime_test.so, or libanqa_runtime_ps1.so when
// MainActivity is started with `--es runtime ps1`, with a game pack's module from
// `--es game <id>`, #92) with the same runner as the Linux anqa_run: the host's Vulkan
// window, audio and input, until Android ends the app. Logs go to logcat, tag "anqa",
// including the validation layer's errors in debug builds.
#include "anqa_host.h"
#include "run.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <string>

#include <dlfcn.h>
#include <jni.h>
#include <sys/stat.h>

namespace {

void log(int32_t level, const char* line) { anqa_host_api()->log(level, line); }

// The directory this library was loaded from: the app's native library directory, where the
// APK's libraries are extracted at install (useLegacyPackaging, launcher/build.gradle.kts).
std::string library_dir() {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<const void*>(&library_dir), &info) || !info.dli_fname) return {};
    const std::string path = info.dli_fname;
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash + 1);
}

}  // namespace

// The touch overlay's buttons (launcher TouchOverlay.kt, #44), from Android's UI thread.
extern "C" JNIEXPORT void JNICALL Java_com_ruqoomtech_anqa_TouchOverlay_nativeButtons(JNIEnv*, jclass, jint buttons) {
    anqa_host_input_touch(static_cast<uint32_t>(buttons));
}

int main(int argc, char** argv) {
    char line[512];
    const int v = SDL_GetVersion();
    std::snprintf(line, sizeof line, "app: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v),
                  SDL_VERSIONNUM_MICRO(v));
    log(PHAL_LOG_INFO, line);
    const std::string dir = library_dir();
    if (dir.empty()) {
        log(PHAL_LOG_ERROR, "app: can't find the app's library directory (dladdr)");
        return 1;
    }
    // The runtime MainActivity was started with (#83; SDL puts "app_process" in argv[0]): only
    // those packaged with the app.
    const std::string runtime = argc > 1 ? argv[1] : "test";
    if (runtime != "test" && runtime != "ps1") {
        std::snprintf(line, sizeof line, "app: no runtime named \"%.64s\" (test or ps1)", runtime.c_str());
        log(PHAL_LOG_ERROR, line);
        return 1;
    }
    // The window size only matters on desktops: SDL's Android windows always fill the screen.
    anqa_run::Options o;
    o.plugin = dir + "libanqa_runtime_" + runtime + ".so";
    // A game pack packaged with the app (#92): its recompiled code, for the runtime to load.
    if (argc > 2) {
        const std::string game = argv[2];
        if (runtime != "ps1" || !anqa_run::pack_id_ok(game)) {
            std::snprintf(line, sizeof line, "app: no %s game pack named \"%.64s\"", runtime.c_str(), game.c_str());
            log(PHAL_LOG_ERROR, line);
            return 1;
        }
        o.module = dir + "libanqa_pack_" + game + ".so";
    }
    // The launcher copies the user's imports here (LauncherActivity, #46).
    const char* files = SDL_GetAndroidInternalStoragePath();
    if (files) {
        o.imports = std::string(files) + "/imports";
        mkdir(o.imports.c_str(), 0700);  // usually there already
        struct stat st {};
        if (stat(o.imports.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) o.imports.clear();  // else run() would refuse it
    }
    if (o.imports.empty()) log(PHAL_LOG_WARN, "app: no imports directory; runtimes see no imports");
    // shortcut: one saves directory per runtime (#88), so every game shares its memory card;
    // game packs (Phase 3) give each game its own.
    if (files) {
        o.saves = std::string(files) + "/saves";
        mkdir(o.saves.c_str(), 0700);
        o.saves += "/" + runtime;
        mkdir(o.saves.c_str(), 0700);
        struct stat st {};
        if (stat(o.saves.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) o.saves.clear();
    }
    if (o.saves.empty()) log(PHAL_LOG_WARN, "app: no saves directory; runtimes keep no saves");
    uint64_t frames = 0;
    const int code = anqa_run::run(o, &frames);
    std::snprintf(line, sizeof line, "app: exit %d after %llu frames", code, static_cast<unsigned long long>(frames));
    log(code == anqa_run::kExitOk ? PHAL_LOG_INFO : PHAL_LOG_ERROR, line);
    return code;
}
