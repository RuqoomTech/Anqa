/* Fixtures for plugin_loader_test: one source, built as five plugins by a define.
 * LOADER_GOOD a working runtime; LOADER_WRONG_ABI the next ABI version; LOADER_NO_SYMBOL
 * rt_get_plugin misspelled; LOADER_NULL rt_get_plugin returns NULL; LOADER_UNRESOLVED needs
 * a function nothing defines. Like a real runtime, they use only the headers. */
#include "rt_plugin.h"

#include <string.h>

static const phal_api* host;
static int frames;

static int p_init(const phal_api* h)
{
    if (!h || h->abi_version != PHAL_ABI_VERSION) return PHAL_ERR_INVALID;
    host = h;
    host->log(PHAL_LOG_INFO, "loader plugin: init");
    frames = 0;
    return PHAL_OK;
}

static int p_load(const rt_manifest* manifest, const char* module_path)
{
    (void)module_path;
    return manifest && strcmp(manifest->platform, "test") == 0 ? PHAL_OK : PHAL_ERR_INVALID;
}

#ifdef LOADER_UNRESOLVED
int anqa_loader_missing_function(void); /* defined nowhere */
static int p_run_frame(void) { return anqa_loader_missing_function(); }
#else
static int p_run_frame(void) { return ++frames >= 2 ? RT_FRAME_EXIT : RT_FRAME_CONTINUE; }
#endif

static int p_save_state(void* buf, size_t* size)
{
    if (!size) return PHAL_ERR_INVALID;
    if (!buf) { *size = 4; return PHAL_OK; }
    if (*size < 4) return PHAL_ERR_INVALID;
    memcpy(buf, "anqa", 4);
    *size = 4;
    return PHAL_OK;
}

static int p_load_state(const void* buf, size_t size)
{
    return buf && size == 4 && memcmp(buf, "anqa", 4) == 0 ? PHAL_OK : PHAL_ERR_INVALID;
}

static void p_shutdown(void) { host = NULL; }

static const rt_plugin plugin = {
#ifdef LOADER_WRONG_ABI
    PHAL_ABI_VERSION + 1,
#else
    PHAL_ABI_VERSION,
#endif
    (uint32_t)sizeof(rt_plugin), "test",
    p_init, p_load, p_run_frame, p_save_state, p_load_state, p_shutdown,
};

#if defined(LOADER_NO_SYMBOL)
RT_EXPORT const rt_plugin* rt_get_plugins(void) { return &plugin; }
#elif defined(LOADER_NULL)
RT_EXPORT const rt_plugin* rt_get_plugin(void) { (void)plugin; return NULL; }
#else
RT_EXPORT const rt_plugin* rt_get_plugin(void) { return &plugin; }
#endif
