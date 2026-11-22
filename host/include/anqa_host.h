/* anqa_host.h: the host library's own interface, for the programs that run plugins
 * (anqa_run on Linux, the Android activity). Not part of the plugin ABI: runtimes only
 * ever see phal.h and rt_plugin.h. */
#ifndef ANQA_HOST_H
#define ANQA_HOST_H

#include "phal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The table passed to rt_plugin.init. Every entry is set; parts not built yet return
 * PHAL_ERR_UNSUPPORTED (or do nothing, for functions without a result). */
const phal_api* anqa_host_api(void);

/* Points a PHAL_ROOT_* at an existing directory (the path itself may be a symlink), or
 * unsets it with NULL; file calls on an unset root return PHAL_ERR_STATE. SAVES must be the
 * running game's own directory, e.g. <saves>/<game id>, set before the game starts. Call
 * only while no plugin is using files: a call running meanwhile is safe (it finishes on the
 * old directory), but a game must not see its roots change under it. Returns PHAL_OK or
 * PHAL_ERR_*. */
int anqa_host_set_root(int32_t root, const char* path);

#ifdef __cplusplus
}
#endif

#endif /* ANQA_HOST_H */
