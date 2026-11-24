// The runtime plugin loader (ADR 0002): dlopen a runtime from any path, then check the
// rt_plugin it returns. Every refusal is logged and copied into the caller's buffer.
#include "anqa_host.h"
#include "host_internal.h"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>

#include <dlfcn.h>
#include <unistd.h>

struct anqa_plugin {
    void* handle;
    const rt_plugin* plugin;
};

namespace {

// Logs "plugin <path>: <what>", copies it into err, and returns code.
[[gnu::format(printf, 5, 6)]]
int refuse(int code, const char* path, char* err, size_t err_size, const char* fmt, ...) {
    char what[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof what, fmt, args);
    va_end(args);
    char line[4096 + sizeof what + 16];  // room for the longest path and the whole reason
    std::snprintf(line, sizeof line, "plugin %s: %s", path, what);
    anqa::log(PHAL_LOG_ERROR, line);
    if (err && err_size) std::snprintf(err, err_size, "%s", line);
    return code;
}

}  // namespace

extern "C" int anqa_plugin_open(const char* path, anqa_plugin** out, char* err, size_t err_size) {
    if (err && err_size) err[0] = '\0';
    const char* shown = path && *path ? path : "(none)";
    if (!out) return refuse(PHAL_ERR_INVALID, shown, err, err_size, "no output pointer");
    *out = nullptr;
    if (!path || !*path) return refuse(PHAL_ERR_INVALID, shown, err, err_size, "no path");

    // A name without '/' makes dlopen search the system's library paths: take it as a file in
    // the current directory instead, so only the file the caller named is ever loaded.
    char file[4096];
    const int n = std::snprintf(file, sizeof file, "%s%s", std::strchr(path, '/') ? "" : "./", path);
    if (n < 0 || static_cast<size_t>(n) >= sizeof file)
        return refuse(PHAL_ERR_INVALID, shown, err, err_size, "path too long");
    if (access(file, R_OK) != 0) {
        const int e = errno;
        if (e == ENOENT || e == ENOTDIR) return refuse(PHAL_ERR_NOT_FOUND, path, err, err_size, "no such file");
        return refuse(PHAL_ERR_IO, path, err, err_size, "can't read it: %s", std::strerror(e));
    }

    // RTLD_NOW: an unresolved symbol fails here, not in the middle of a game. RTLD_LOCAL: one
    // plugin's symbols never resolve another's.
    void* handle = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* e = dlerror();
        return refuse(PHAL_ERR_INVALID, path, err, err_size, "%s", e ? e : "not a loadable library");
    }
    const auto get = reinterpret_cast<rt_get_plugin_fn>(dlsym(handle, RT_GET_PLUGIN_SYMBOL));
    int rc = PHAL_OK;
    const rt_plugin* p = nullptr;
    if (!get) {
        rc = refuse(PHAL_ERR_INVALID, path, err, err_size, "no %s symbol", RT_GET_PLUGIN_SYMBOL);
    } else if (!(p = get())) {
        rc = refuse(PHAL_ERR_INVALID, path, err, err_size, "%s returned NULL", RT_GET_PLUGIN_SYMBOL);
    } else if ((rc = rt_plugin_check(p)) == PHAL_ERR_UNSUPPORTED) {
        refuse(rc, path, err, err_size, "built for ABI version %u, this host is version %u",
               p->abi_version, PHAL_ABI_VERSION);
    } else if (rc != PHAL_OK) {
        refuse(rc, path, err, err_size, "rt_plugin is missing a v1 function or platform_id");
    }
    if (rc == PHAL_OK && !(*out = new (std::nothrow) anqa_plugin{handle, p}))
        rc = refuse(PHAL_ERR_NO_MEMORY, path, err, err_size, "out of memory");
    if (rc != PHAL_OK) {
        dlclose(handle);  // after the messages: they read the plugin's memory
        return rc;
    }
    char line[4096 + 128];
    std::snprintf(line, sizeof line, "plugin %s: platform %s, ABI v%u", path, p->platform_id, p->abi_version);
    anqa::log(PHAL_LOG_INFO, line);
    return rc;
}

extern "C" const rt_plugin* anqa_plugin_get(const anqa_plugin* p) { return p ? p->plugin : nullptr; }

extern "C" void anqa_plugin_close(anqa_plugin* p) {
    if (!p) return;
    dlclose(p->handle);
    delete p;
}
