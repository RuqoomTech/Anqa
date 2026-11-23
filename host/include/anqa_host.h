/* anqa_host.h: the host library's own interface, for the programs that run plugins
 * (anqa_run on Linux, the Android activity). Not part of the plugin ABI: runtimes only
 * ever see phal.h and rt_plugin.h. */
#ifndef ANQA_HOST_H
#define ANQA_HOST_H

#include "phal.h"
#include "rt_plugin.h"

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

/* A loaded runtime plugin (ADR 0002). */
typedef struct anqa_plugin anqa_plugin;

/* Loads the runtime library at `path` and checks its rt_plugin (rt_plugin_check). The path
 * is used as given, from wherever the file came from; a bare name such as "x.so" means that
 * file in the current directory, never a search of the system's library paths. Every
 * symbol must resolve now. On success *out is set; otherwise *out is NULL, the library is
 * unloaded, and "plugin <path>: <reason>" is logged and, if err is not NULL, copied into it
 * (cut to err_size). That text is English, for logs: the launcher shows its own translated
 * message, chosen by the return code. Returns PHAL_OK, PHAL_ERR_NOT_FOUND (no such file),
 * PHAL_ERR_IO (can't read it), PHAL_ERR_UNSUPPORTED (a different ABI version),
 * PHAL_ERR_INVALID (not a loadable library, no rt_get_plugin, or a bad rt_plugin) or
 * PHAL_ERR_NO_MEMORY. Opening the same file again gives the same library, static state
 * included, and Android's linker may treat two files with the same soname as one: load one
 * copy of a runtime at a time. */
int anqa_plugin_open(const char* path, anqa_plugin** out, char* err, size_t err_size);
/* The plugin's table, valid until anqa_plugin_close; NULL for NULL. */
const rt_plugin* anqa_plugin_get(const anqa_plugin* p);
/* Unloads it; call after rt_plugin.shutdown, or before init. NULL does nothing. */
void anqa_plugin_close(anqa_plugin* p);

#ifdef __cplusplus
}
#endif

#endif /* ANQA_HOST_H */
