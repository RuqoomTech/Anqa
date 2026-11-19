/* rt_plugin.h: the console runtime plugin ABI, version 1 (ADR 0002).
 *
 * A runtime is a shared library that exports rt_get_plugin. The host loads it from any
 * path, checks it with rt_plugin_check, then calls, all on the frame thread:
 *   init -> load -> run_frame (once per displayed frame) ... -> shutdown
 * save_state and load_state are called between frames. Conventions are those of phal.h.
 */
#ifndef ANQA_RT_PLUGIN_H
#define ANQA_RT_PLUGIN_H

#include "phal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The parsed game manifest (manifests/_template.toml). Valid only during rt_plugin.load;
 * copy what you need. The runtime parses any other keys from `toml` itself. */
typedef struct rt_manifest {
    uint32_t size;       /* set by the host */
    uint32_t module_abi; /* `module_abi` key: the game module ABI this runtime must accept */
    const char* id;
    const char* platform;
    const char* title;
    const char* toml;    /* the whole manifest file */
} rt_manifest;

/* run_frame results; negative values are PHAL_ERR_* errors. */
#define RT_FRAME_CONTINUE 0
#define RT_FRAME_EXIT     1 /* the game asked to quit */

typedef struct rt_plugin {
    uint32_t abi_version;    /* PHAL_ABI_VERSION the plugin was built with */
    uint32_t size;           /* sizeof(rt_plugin) the plugin was built with */
    const char* platform_id; /* "xbox", "x360", "ps1", "ps2", "ps3", or "test" */

    /* Keep `host`: it stays valid until shutdown returns. */
    int (*init)(const phal_api* host);
    /* module_path: the game module .so to load, or NULL for a runtime without one. */
    int (*load)(const rt_manifest* manifest, const char* module_path);
    int (*run_frame)(void); /* RT_FRAME_* or PHAL_ERR_* */
    /* With buf == NULL, set *size to the bytes needed. Otherwise *size is the buffer size
     * on entry and the bytes written on return. */
    int (*save_state)(void* buf, size_t* size);
    int (*load_state)(const void* buf, size_t size);
    void (*shutdown)(void);
} rt_plugin;

#if defined(_WIN32)
#define RT_EXPORT_ATTR __declspec(dllexport)
#else
#define RT_EXPORT_ATTR __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
#define RT_EXPORT extern "C" RT_EXPORT_ATTR
#else
#define RT_EXPORT RT_EXPORT_ATTR
#endif

/* Every runtime defines exactly this: RT_EXPORT const rt_plugin* rt_get_plugin(void) { ... } */
#define RT_GET_PLUGIN_SYMBOL "rt_get_plugin"
typedef const rt_plugin* (*rt_get_plugin_fn)(void);

/* Size of the v1 struct, through `shutdown`. Fixed: members appended later don't change it,
 * so a plugin built against an older header keeps passing rt_plugin_check. */
#define RT_PLUGIN_V1_SIZE (offsetof(rt_plugin, shutdown) + sizeof(((rt_plugin*)0)->shutdown))

/* True if the plugin's rt_plugin has `member`; use it for members after `shutdown`. */
#define RT_HAS(p, member) \
    (offsetof(rt_plugin, member) + sizeof(((rt_plugin*)0)->member) <= (p)->size)

/* The loader's check: PHAL_OK, or PHAL_ERR_UNSUPPORTED for a different ABI version and
 * PHAL_ERR_INVALID for a missing v1 field. */
static inline int rt_plugin_check(const rt_plugin* p)
{
    if (!p) return PHAL_ERR_INVALID;
    if (p->abi_version != PHAL_ABI_VERSION) return PHAL_ERR_UNSUPPORTED;
    if (p->size < RT_PLUGIN_V1_SIZE || !p->platform_id || !p->init || !p->load ||
        !p->run_frame || !p->save_state || !p->load_state || !p->shutdown)
        return PHAL_ERR_INVALID;
    return PHAL_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* ANQA_RT_PLUGIN_H */
