// The Android app's native entry (#40, #41, #42, #83): SDL's Java side (SDLActivity) loads
// libSDL3.so and then libanqa_host.so, and runs SDL_main on its own thread. It runs a runtime
// packaged next to this library (libanqa_runtime_test.so, or libanqa_runtime_ps1.so when
// MainActivity is started with `--es runtime ps1`, with a game pack's module from
// `--es game <id>`, #92) with the same runner as the Linux anqa_run: the host's Vulkan
// window, audio and input, until Android ends the app. Logs go to logcat, tag "anqa",
// including the validation layer's errors in debug builds.
// The runtime reads the user's dump and BIOS where they live, through the launcher (ADR 0019).
#include "anqa_host.h"
#include "run.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstring>
#include <string>

#include <dlfcn.h>
#include <jni.h>
#include <sys/stat.h>
#include <unistd.h>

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

// The launcher's DumpFiles (ADR 0019), found on SDL's main thread: FindClass on a thread the
// runtime made would search the system's classes, not the app's.
jclass g_dump_files = nullptr;
jmethodID g_dump_open = nullptr;

// The imports root: each file is one of the user's own documents, wherever it lives, or an
// entry in a zip among them (ADR 0020), opened by DumpFiles.open and read in place. The path goes
// as UTF-8 bytes: a CUE sheet's names may not be valid modified UTF-8, which NewStringUTF needs.
// DumpFiles.open answers {fd, kind, offset, packed size, size}, or {PHAL_ERR_*}.
int open_document(void*, const char* path, anqa_root_file* out) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());  // attaches this thread if needed
    if (!env) return PHAL_ERR_IO;
    const jsize len = static_cast<jsize>(std::strlen(path));
    jbyteArray bytes = env->NewByteArray(len);
    if (!bytes) {
        env->ExceptionClear();
        return PHAL_ERR_NO_MEMORY;
    }
    env->SetByteArrayRegion(bytes, 0, len, reinterpret_cast<const jbyte*>(path));
    auto* result = static_cast<jlongArray>(env->CallStaticObjectMethod(g_dump_files, g_dump_open, bytes));
    env->DeleteLocalRef(bytes);
    if (env->ExceptionCheck()) {  // DumpFiles.open catches its own; this is a JNI failure
        env->ExceptionClear();
        return PHAL_ERR_IO;
    }
    jlong v[5] = {PHAL_ERR_IO, 0, 0, 0, 0};
    const jsize n = result ? env->GetArrayLength(result) : 0;
    if (n == 1 || n == 5) env->GetLongArrayRegion(result, 0, n, v);
    if (result) env->DeleteLocalRef(result);
    if (v[0] < 0) return v[0] >= PHAL_ERR_DEVICE_LOST ? static_cast<int>(v[0]) : PHAL_ERR_IO;
    if (n != 5 || v[0] > INT32_MAX || v[1] < 0 || v[2] < 0 || v[3] < 0 || v[4] < 0) {
        if (v[0] <= INT32_MAX) close(static_cast<int>(v[0]));  // ours to close: phal won't see it
        return PHAL_ERR_IO;
    }
    *out = {static_cast<int32_t>(v[0]), static_cast<uint32_t>(v[1]), static_cast<uint64_t>(v[2]),
            static_cast<uint64_t>(v[3]), static_cast<uint64_t>(v[4])};
    return PHAL_OK;
}

// Sets the imports root to open_document; false if DumpFiles can't be found.
bool set_imports() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    if (!env) return false;
    jclass c = g_dump_files ? nullptr : env->FindClass("com/ruqoomtech/anqa/DumpFiles");  // once per process
    if (c) {
        g_dump_files = static_cast<jclass>(env->NewGlobalRef(c));
        env->DeleteLocalRef(c);
        g_dump_open = env->GetStaticMethodID(g_dump_files, "open", "([B)[J");
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    return g_dump_files && g_dump_open &&
           anqa_host_set_root_opener(PHAL_ROOT_IMPORTS, open_document, nullptr) == PHAL_OK;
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
    // Games run in landscape, either way up (the launcher stays portrait). The manifest asks
    // for it too (sensorLandscape); SDL turns this hint into USER_LANDSCAPE when it makes the
    // window, which also honours the phone's rotation lock. Without it SDL would pick its own.
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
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
    // The user's dump and BIOS, read where they live (ADR 0019); o.imports stays empty, so
    // run() leaves this root alone.
    if (!set_imports()) log(PHAL_LOG_WARN, "app: can't reach the launcher's DumpFiles; runtimes see no imports");
    const char* files = SDL_GetAndroidInternalStoragePath();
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
