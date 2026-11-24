/* Fixtures for runner_test: one source, built as six plugins by a define. RUNNER_OK runs until
 * stopped; RUNNER_EXIT quits at its 10th frame; RUNNER_FRAME_ERROR fails its 3rd frame;
 * RUNNER_BAD_RESULT returns a run_frame result that doesn't exist; RUNNER_INIT_ERROR and
 * RUNNER_LOAD_ERROR fail those calls. Each one checks the host the runner gives it: load opens
 * audio (and leaves it open for the host to close), every frame reads the keyboard pad. */
#include "rt_plugin.h"

#include <string.h>

static const phal_api* host;
static int frames;

static int p_init(const phal_api* h)
{
#ifdef RUNNER_INIT_ERROR
    (void)h;
    return PHAL_ERR_NO_MEMORY;
#else
    if (!h || h->abi_version != PHAL_ABI_VERSION) return PHAL_ERR_INVALID;
    host = h;
    frames = 0;
    return PHAL_OK;
#endif
}

static int p_load(const rt_manifest* manifest, const char* module_path)
{
#ifdef RUNNER_LOAD_ERROR
    (void)manifest;
    (void)module_path;
    return PHAL_ERR_NOT_FOUND;
#else
    if (!manifest || manifest->size < sizeof(rt_manifest) || strcmp(manifest->platform, "test") != 0 ||
        !manifest->id || !manifest->title || !manifest->toml)
        return PHAL_ERR_INVALID;
    /* runner_test passes this path; the anqa_run_headless test passes none. */
    if (module_path && strcmp(module_path, "game.so") != 0) return PHAL_ERR_INVALID;
    return host->audio_open(48000, 2);
#endif
}

static int p_run_frame(void)
{
    phal_pad pad;
    int r;
    memset(&pad, 0, sizeof pad);
    pad.size = sizeof pad;
    r = host->input_pad(0, &pad);
    if (r != PHAL_OK) return r;
    if (pad.source != PHAL_PAD_KEYBOARD) return PHAL_ERR_STATE;
    ++frames;
#if defined(RUNNER_EXIT)
    return frames == 10 ? RT_FRAME_EXIT : RT_FRAME_CONTINUE;
#elif defined(RUNNER_FRAME_ERROR)
    return frames == 3 ? PHAL_ERR_IO : RT_FRAME_CONTINUE;
#elif defined(RUNNER_BAD_RESULT)
    return 2;
#else
    return RT_FRAME_CONTINUE;
#endif
}

static int p_save_state(void* buf, size_t* size)
{
    (void)buf;
    (void)size;
    return PHAL_ERR_UNSUPPORTED;
}

static int p_load_state(const void* buf, size_t size)
{
    (void)buf;
    (void)size;
    return PHAL_ERR_UNSUPPORTED;
}

static void p_shutdown(void) { host = NULL; }

static const rt_plugin plugin = {
    PHAL_ABI_VERSION, (uint32_t)sizeof(rt_plugin), "test",
    p_init, p_load, p_run_frame, p_save_state, p_load_state, p_shutdown,
};

RT_EXPORT const rt_plugin* rt_get_plugin(void) { return &plugin; }
