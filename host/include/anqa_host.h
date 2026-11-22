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

#ifdef __cplusplus
}
#endif

#endif /* ANQA_HOST_H */
