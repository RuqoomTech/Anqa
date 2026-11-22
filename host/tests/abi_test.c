/* ABI v1 test for phal.h and rt_plugin.h. Written in the common subset of C11 and C++20:
 * built once as C (abi_test.c) and once as C++ (abi_test.cpp includes this file).
 * A stub host and a stub plugin call through every entry point. */
#include "rt_plugin.h"

#include <string.h>

#ifdef __cplusplus
#define STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

/* ABI v1 layout on our 64-bit targets (arm64 Android, x86-64 Linux). If one of these fails,
 * the ABI changed: append members instead, or bump PHAL_ABI_VERSION with an ADR. */
#define PHAL_API_FUNCTIONS 30
STATIC_ASSERT(sizeof(void*) == 8, "ABI v1 targets 64-bit only");
STATIC_ASSERT(offsetof(phal_api, log) == 8, "phal_api header is two uint32_t");
STATIC_ASSERT(sizeof(phal_api) == 8 + PHAL_API_FUNCTIONS * sizeof(void*), "phal_api function count");
STATIC_ASSERT(offsetof(phal_api, input_pad) == 8 + (PHAL_API_FUNCTIONS - 1) * sizeof(void*), "input_pad is last");
STATIC_ASSERT(sizeof(phal_vulkan) == 48, "phal_vulkan layout");
STATIC_ASSERT(sizeof(phal_frame) == 40, "phal_frame layout");
STATIC_ASSERT(sizeof(phal_pad) == 40, "phal_pad layout");
STATIC_ASSERT(sizeof(rt_manifest) == 40, "rt_manifest layout");
STATIC_ASSERT(sizeof(rt_plugin) == 64, "rt_plugin layout");
STATIC_ASSERT(offsetof(rt_plugin, init) == 16, "rt_plugin header");
STATIC_ASSERT(RT_PLUGIN_V1_SIZE == 64, "the v1 prefix never changes size");

static int failures;
#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) {                                                             \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
            failures++;                                                            \
        }                                                                          \
    } while (0)

/* ---- Stub host: function n sets bit n of `calls`. ---- */
static uint64_t calls;
static char last_log[600];
static char dummy_object[1]; /* stands in for every opaque handle */
#define CALLED(n) (calls |= (uint64_t)1 << (n))
#define HANDLE(type) ((type*)(void*)dummy_object)

static void s_log(int32_t level, const char* message) { (void)level; snprintf(last_log, sizeof last_log, "%s", message); CALLED(0); }
static uint64_t s_time_ns(void) { CALLED(1); return 42; }
static void s_sleep_ns(uint64_t ns) { (void)ns; CALLED(2); }
static int s_file_open(int32_t root, const char* path, uint32_t flags, phal_file** out) { (void)root; (void)path; (void)flags; *out = HANDLE(phal_file); CALLED(3); return PHAL_OK; }
static int64_t s_file_read_at(phal_file* f, uint64_t offset, void* buf, uint64_t size) { (void)f; (void)offset; (void)buf; CALLED(4); return (int64_t)size; }
static int64_t s_file_write_at(phal_file* f, uint64_t offset, const void* buf, uint64_t size) { (void)f; (void)offset; (void)buf; CALLED(5); return (int64_t)size; }
static int64_t s_file_size(phal_file* f) { (void)f; CALLED(6); return 1; }
static void s_file_close(phal_file* f) { (void)f; CALLED(7); }
static int s_file_remove(int32_t root, const char* path) { (void)root; (void)path; CALLED(8); return PHAL_OK; }
static int s_dir_create(int32_t root, const char* path) { (void)root; (void)path; CALLED(9); return PHAL_OK; }
static int s_dir_list(int32_t root, const char* path, phal_dir_fn fn, void* user) { (void)root; (void)path; CALLED(10); fn(user, "a.sav", 0); return PHAL_OK; }
static int s_thread_create(phal_thread_fn fn, void* user, const char* name, int32_t core, phal_thread** out) { (void)name; (void)core; fn(user); *out = HANDLE(phal_thread); CALLED(11); return PHAL_OK; }
static int s_thread_join(phal_thread* t) { (void)t; CALLED(12); return PHAL_OK; }
static int s_thread_pin_current(int32_t core) { (void)core; CALLED(13); return PHAL_OK; }
static uint32_t s_cpu_count(int32_t core) { (void)core; CALLED(14); return 8; }
static int s_fiber_from_thread(phal_fiber** out) { *out = HANDLE(phal_fiber); CALLED(15); return PHAL_OK; }
static int s_fiber_create(size_t stack_size, phal_fiber_fn fn, void* user, phal_fiber** out) { (void)stack_size; (void)fn; (void)user; *out = HANDLE(phal_fiber); CALLED(16); return PHAL_OK; }
static void s_fiber_switch(phal_fiber* to) { (void)to; CALLED(17); }
static phal_fiber* s_fiber_current(void) { CALLED(18); return HANDLE(phal_fiber); }
static void s_fiber_destroy(phal_fiber* f) { (void)f; CALLED(19); }
static phal_vulkan s_vulkan;
static const phal_vulkan* s_video_vulkan(void) { CALLED(20); return &s_vulkan; }
static int s_video_configure(uint32_t width, uint32_t height) { (void)width; (void)height; CALLED(21); return PHAL_OK; }
static int s_video_begin_frame(phal_frame* out) { CHECK(out->size == sizeof(phal_frame)); out->width = 640; out->height = 480; out->format = VK_FORMAT_R8G8B8A8_UNORM; out->index = 0; CALLED(22); return PHAL_OK; }
static int s_video_end_frame(const VkCommandBuffer* cmds, uint32_t count) { (void)cmds; CALLED(23); return count ? PHAL_OK : PHAL_ERR_INVALID; }
static int s_video_queue_submit(const VkSubmitInfo* submits, uint32_t count, VkFence fence) { (void)submits; (void)count; (void)fence; CALLED(24); return PHAL_OK; }
static int s_audio_open(uint32_t sample_rate, uint32_t channels) { (void)sample_rate; CALLED(25); return channels == 1 || channels == 2 ? PHAL_OK : PHAL_ERR_INVALID; }
static int s_audio_queue(const float* samples, uint32_t frames) { (void)samples; (void)frames; CALLED(26); return PHAL_OK; }
static uint32_t s_audio_queued_frames(void) { CALLED(27); return 0; }
static void s_audio_close(void) { CALLED(28); }
static int s_input_pad(uint32_t index, phal_pad* out) { CHECK(out->size == sizeof(phal_pad)); out->connected = index == 0; out->source = PHAL_PAD_GAMEPAD; out->buttons = PHAL_BTN_SOUTH; CALLED(29); return PHAL_OK; }

static void make_host(phal_api* a)
{
    memset(a, 0, sizeof *a);
    a->abi_version = PHAL_ABI_VERSION;
    a->size = (uint32_t)sizeof *a;
    a->log = s_log;
    a->time_ns = s_time_ns;
    a->sleep_ns = s_sleep_ns;
    a->file_open = s_file_open;
    a->file_read_at = s_file_read_at;
    a->file_write_at = s_file_write_at;
    a->file_size = s_file_size;
    a->file_close = s_file_close;
    a->file_remove = s_file_remove;
    a->dir_create = s_dir_create;
    a->dir_list = s_dir_list;
    a->thread_create = s_thread_create;
    a->thread_join = s_thread_join;
    a->thread_pin_current = s_thread_pin_current;
    a->cpu_count = s_cpu_count;
    a->fiber_from_thread = s_fiber_from_thread;
    a->fiber_create = s_fiber_create;
    a->fiber_switch = s_fiber_switch;
    a->fiber_current = s_fiber_current;
    a->fiber_destroy = s_fiber_destroy;
    a->video_vulkan = s_video_vulkan;
    a->video_configure = s_video_configure;
    a->video_begin_frame = s_video_begin_frame;
    a->video_end_frame = s_video_end_frame;
    a->video_queue_submit = s_video_queue_submit;
    a->audio_open = s_audio_open;
    a->audio_queue = s_audio_queue;
    a->audio_queued_frames = s_audio_queued_frames;
    a->audio_close = s_audio_close;
    a->input_pad = s_input_pad;
}

/* ---- Stub plugin: run_frame calls every host function once. ---- */
static const phal_api* host;
static int dir_entries;
static int thread_ran;

static int on_dir_entry(void* user, const char* name, uint32_t is_dir) { (void)user; (void)name; (void)is_dir; dir_entries++; return 0; }
static void worker(void* user) { (void)user; thread_ran = 1; }
static void fiber_main(void* user) { (void)user; }

static int p_init(const phal_api* h) { host = h; return PHAL_OK; }
static int p_load(const rt_manifest* m, const char* module_path) { (void)module_path; return m && m->id ? PHAL_OK : PHAL_ERR_INVALID; }

static int p_run_frame(void)
{
    phal_file* file = NULL;
    phal_thread* thread = NULL;
    phal_fiber* fiber = NULL;
    phal_frame frame;
    phal_pad pad;
    char byte = 'x';
    float silence[2] = {0.0f, 0.0f};
    VkCommandBuffer cmd = VK_NULL_HANDLE;

    phal_logf(host, PHAL_LOG_INFO, "frame %u at %llu ns", 0u, (unsigned long long)host->time_ns());
    host->sleep_ns(1);

    CHECK(host->file_open(PHAL_ROOT_SAVES, "a.sav", PHAL_OPEN_READ | PHAL_OPEN_WRITE | PHAL_OPEN_TRUNCATE, &file) == PHAL_OK);
    CHECK(host->file_write_at(file, 0, &byte, 1) == 1);
    CHECK(host->file_read_at(file, 0, &byte, 1) == 1);
    CHECK(host->file_size(file) == 1);
    host->file_close(file);
    CHECK(host->file_remove(PHAL_ROOT_SAVES, "a.sav") == PHAL_OK);
    CHECK(host->dir_create(PHAL_ROOT_CACHE, "shaders") == PHAL_OK);
    CHECK(host->dir_list(PHAL_ROOT_SAVES, "", on_dir_entry, NULL) == PHAL_OK && dir_entries == 1);

    CHECK(host->thread_create(worker, NULL, "worker", PHAL_CORE_BIG, &thread) == PHAL_OK && thread_ran);
    CHECK(host->thread_join(thread) == PHAL_OK);
    CHECK(host->thread_pin_current(PHAL_CORE_ANY) == PHAL_OK);
    CHECK(host->cpu_count(PHAL_CORE_ANY) == 8);

    CHECK(host->fiber_from_thread(&fiber) == PHAL_OK);
    CHECK(host->fiber_create(0, fiber_main, NULL, &fiber) == PHAL_OK);
    host->fiber_switch(fiber);
    CHECK(host->fiber_current() != NULL);
    host->fiber_destroy(fiber);

    CHECK(host->video_vulkan() != NULL);
    CHECK(host->video_configure(640, 480) == PHAL_OK);
    frame.size = (uint32_t)sizeof frame;
    CHECK(host->video_begin_frame(&frame) == PHAL_OK && frame.width == 640 && frame.format == VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(host->video_end_frame(&cmd, 1) == PHAL_OK);
    CHECK(host->video_queue_submit(NULL, 0, VK_NULL_HANDLE) == PHAL_OK);

    CHECK(host->audio_open(48000, 2) == PHAL_OK);
    CHECK(host->audio_queue(silence, 1) == PHAL_OK);
    CHECK(host->audio_queued_frames() == 0);
    host->audio_close();

    pad.size = (uint32_t)sizeof pad;
    CHECK(host->input_pad(0, &pad) == PHAL_OK && pad.connected && (pad.buttons & PHAL_BTN_SOUTH));
    return RT_FRAME_EXIT;
}

static int p_save_state(void* buf, size_t* size)
{
    if (!buf) { *size = 4; return PHAL_OK; }
    if (*size < 4) return PHAL_ERR_INVALID;
    memcpy(buf, "anqa", 4);
    *size = 4;
    return PHAL_OK;
}

static int p_load_state(const void* buf, size_t size) { return size == 4 && memcmp(buf, "anqa", 4) == 0 ? PHAL_OK : PHAL_ERR_INVALID; }
static void p_shutdown(void) { host = NULL; }

static const rt_plugin plugin = {
    PHAL_ABI_VERSION, (uint32_t)sizeof(rt_plugin), "test",
    p_init, p_load, p_run_frame, p_save_state, p_load_state, p_shutdown,
};

RT_EXPORT const rt_plugin* rt_get_plugin(void) { return &plugin; }

int main(void)
{
    phal_api api;
    rt_get_plugin_fn get = rt_get_plugin;
    const rt_plugin* p = get();
    rt_plugin bad;
    rt_manifest manifest;
    char state[8];
    size_t state_size = 0;

    make_host(&api);

    /* The loader's check. */
    CHECK(rt_plugin_check(p) == PHAL_OK);
    CHECK(strcmp(p->platform_id, "test") == 0);
    CHECK(rt_plugin_check(NULL) == PHAL_ERR_INVALID);
    bad = *p; bad.abi_version = PHAL_ABI_VERSION + 1;
    CHECK(rt_plugin_check(&bad) == PHAL_ERR_UNSUPPORTED);
    bad = *p; bad.size = (uint32_t)offsetof(rt_plugin, shutdown);
    CHECK(rt_plugin_check(&bad) == PHAL_ERR_INVALID);
    /* Regression (Codex review on #51): the check uses the fixed v1 size, so a plugin
     * reporting exactly v1 passes, and so does a newer, larger one. */
    bad = *p; bad.size = (uint32_t)RT_PLUGIN_V1_SIZE;
    CHECK(rt_plugin_check(&bad) == PHAL_OK && RT_HAS(&bad, shutdown));
    bad = *p; bad.size = (uint32_t)RT_PLUGIN_V1_SIZE + 8;
    CHECK(rt_plugin_check(&bad) == PHAL_OK);
    bad = *p; bad.size = (uint32_t)offsetof(rt_plugin, shutdown);
    CHECK(!RT_HAS(&bad, shutdown));
    bad = *p; bad.run_frame = NULL;
    CHECK(rt_plugin_check(&bad) == PHAL_ERR_INVALID);
    bad = *p; bad.platform_id = NULL;
    CHECK(rt_plugin_check(&bad) == PHAL_ERR_INVALID);

    /* Lifecycle, with every host function reached from the plugin. */
    memset(&manifest, 0, sizeof manifest);
    manifest.size = (uint32_t)sizeof manifest;
    manifest.module_abi = 1;
    manifest.id = "test-pattern";
    manifest.platform = "test";
    manifest.title = "Test pattern";
    manifest.toml = "id = \"test-pattern\"\nplatform = \"test\"\n";
    CHECK(p->init(&api) == PHAL_OK);
    CHECK(p->load(&manifest, NULL) == PHAL_OK);
    CHECK(p->run_frame() == RT_FRAME_EXIT);
    CHECK(calls == ((uint64_t)1 << PHAL_API_FUNCTIONS) - 1);
    CHECK(strcmp(last_log, "frame 0 at 42 ns") == 0);
    CHECK(p->save_state(NULL, &state_size) == PHAL_OK && state_size == 4);
    state_size = sizeof state;
    CHECK(p->save_state(state, &state_size) == PHAL_OK && state_size == 4);
    CHECK(p->load_state(state, state_size) == PHAL_OK);
    p->shutdown();

    /* PHAL_HAS against an older host whose table ends before input_pad. */
    CHECK(PHAL_HAS(&api, input_pad));
    api.size = (uint32_t)offsetof(phal_api, input_pad);
    CHECK(!PHAL_HAS(&api, input_pad));
    CHECK(PHAL_HAS(&api, audio_close));

    if (failures) fprintf(stderr, "%d check(s) failed\n", failures);
    return failures ? 1 : 0;
}
