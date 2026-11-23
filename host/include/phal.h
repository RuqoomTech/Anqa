/* phal.h: the Anqa host API, ABI version 1.
 *
 * Every console runtime reaches the device only through this table of functions
 * (ADR 0002). The host passes it to rt_plugin.init (rt_plugin.h).
 *
 * Conventions:
 * - Functions that can fail return int: PHAL_OK (0) or a negative PHAL_ERR_* code.
 * - Structs use fixed-width types and Vulkan types only (Vulkan enums are 32-bit).
 * - Strings are UTF-8 and NUL-terminated. Paths use '/'.
 * - Handles are opaque. Whoever creates an object destroys it through the host; never
 *   free() host memory in a plugin or the other way round.
 * - Structs that carry a `size` field may grow at the end in later versions. For an
 *   output struct the caller zeroes it, sets `size` to sizeof(struct) before the call,
 *   and the host fills at most that many bytes; fields an older host doesn't know stay 0.
 *   Check for newer phal_api members with PHAL_HAS.
 * - Each function says which threads may call it. "Any thread" means it is thread-safe.
 *   "Frame thread" means the thread the host calls rt_plugin.run_frame on.
 */
#ifndef ANQA_PHAL_H
#define ANQA_PHAL_H

/* Fibers share the thread's x18 on AArch64 (ADR 0004), so code built with Clang's shadow call
 * stack would mix return addresses across fibers. Refuse such builds. */
#if defined(__has_feature)
#if __has_feature(shadow_call_stack)
#error "phal.h: don't build with -fsanitize=shadow-call-stack; fibers share x18 (ADR 0004)"
#endif
#endif

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <vulkan/vulkan_core.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped only for breaking changes, with an ADR (ADR 0002). Appending members is not one. */
#define PHAL_ABI_VERSION 1u

/* ---- Results ---- */
#define PHAL_OK               0
#define PHAL_ERR_INVALID     -1 /* bad argument */
#define PHAL_ERR_NOT_FOUND   -2 /* file, directory or pad does not exist */
#define PHAL_ERR_DENIED      -3 /* path escapes its root, or the root is read-only */
#define PHAL_ERR_IO          -4 /* storage error */
#define PHAL_ERR_NO_MEMORY   -5
#define PHAL_ERR_UNSUPPORTED -6 /* not available on this device or in this ABI */
#define PHAL_ERR_STATE       -7 /* called at the wrong time, e.g. end_frame without begin_frame */
#define PHAL_ERR_DEVICE_LOST -8 /* Vulkan device lost; the runtime should shut down */

/* ---- Logging ---- */
#define PHAL_LOG_DEBUG 0
#define PHAL_LOG_INFO  1
#define PHAL_LOG_WARN  2
#define PHAL_LOG_ERROR 3

/* ---- Files ---- */
/* Every path is relative to one root and separated by '/'. "..", absolute paths and every
 * symlink inside a root are refused with PHAL_ERR_DENIED. Empty or "." components and
 * backslashes are PHAL_ERR_INVALID. "" names the root itself, for dir_create and dir_list
 * only. Only regular files and directories are visible; dir_list skips everything else, and
 * names no path can reach (e.g. with a backslash). */
#define PHAL_ROOT_DATA    0 /* read-only: the running game pack */
#define PHAL_ROOT_IMPORTS 1 /* read-only: the user's imported dumps */
#define PHAL_ROOT_SAVES   2 /* read-write: saves of the running game only */
#define PHAL_ROOT_CACHE   3 /* read-write: the host may clear it whenever no game runs */

#define PHAL_OPEN_READ   1u /* open an existing file for reading */
#define PHAL_OPEN_WRITE  2u /* open for writing, create if missing (not on read-only roots);
                             * add PHAL_OPEN_READ to read through the same handle */
#define PHAL_OPEN_TRUNCATE 4u /* with PHAL_OPEN_WRITE: cut the file to 0 bytes */

typedef struct phal_file phal_file;

/* Called once per directory entry; return non-zero to stop listing. is_dir is 0 or 1. */
typedef int (*phal_dir_fn)(void* user, const char* name, uint32_t is_dir);

/* ---- Threads and fibers ---- */
#define PHAL_CORE_ANY    0 /* let the scheduler decide */
#define PHAL_CORE_BIG    1 /* the device's fastest cores */
#define PHAL_CORE_LITTLE 2 /* the device's efficiency cores */

typedef struct phal_thread phal_thread;
typedef struct phal_fiber phal_fiber;
typedef void (*phal_thread_fn)(void* user);
/* A fiber function must never return; if it does, the host logs an error and aborts. */
typedef void (*phal_fiber_fn)(void* user);

/* ---- Video ---- */
/* The host's Vulkan objects. Valid from rt_plugin.init until rt_plugin.shutdown. */
typedef struct phal_vulkan {
    uint32_t size;        /* set by the host */
    uint32_t api_version; /* at least VK_API_VERSION_1_1 (ADR 0003) */
    PFN_vkGetInstanceProcAddr get_instance_proc_addr; /* load every other function from this */
    VkInstance instance;
    VkPhysicalDevice physical_device;
    VkDevice device;
    uint32_t queue_family; /* create command pools for this family */
    uint32_t reserved;
} phal_vulkan;

/* The image the plugin renders one frame into. The host owns it.
 * At begin_frame its contents are undefined and its layout is VK_IMAGE_LAYOUT_UNDEFINED.
 * The plugin's command buffers must leave it in VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL with
 * its writes made available to VK_PIPELINE_STAGE_TRANSFER_BIT. The host then scales it to
 * the screen (or reads it back in headless runs). Format VK_FORMAT_R8G8B8A8_UNORM; usage
 * COLOR_ATTACHMENT, STORAGE, SAMPLED, TRANSFER_SRC and TRANSFER_DST. */
typedef struct phal_frame {
    uint32_t size; /* set by the caller */
    uint32_t width;
    uint32_t height;
    VkFormat format;
    VkImage image;
    VkImageView view;
    uint64_t index; /* counts frames from 0 */
} phal_frame;

/* ---- Audio ---- */
/* Samples are float32 in [-1, 1], channels interleaved. */

/* ---- Input ---- */
/* Pads only. A physical gamepad, the keyboard and the touch overlay each appear as a pad.
 * Buttons are named by position, not by any console's labels. */
#define PHAL_MAX_PADS 8u

#define PHAL_BTN_SOUTH          (1u << 0)
#define PHAL_BTN_EAST           (1u << 1)
#define PHAL_BTN_WEST           (1u << 2)
#define PHAL_BTN_NORTH          (1u << 3)
#define PHAL_BTN_LEFT_SHOULDER  (1u << 4)
#define PHAL_BTN_RIGHT_SHOULDER (1u << 5)
#define PHAL_BTN_LEFT_STICK     (1u << 6)
#define PHAL_BTN_RIGHT_STICK    (1u << 7)
#define PHAL_BTN_START          (1u << 8)
#define PHAL_BTN_SELECT         (1u << 9)
#define PHAL_BTN_GUIDE          (1u << 10)
#define PHAL_BTN_DPAD_UP        (1u << 11)
#define PHAL_BTN_DPAD_DOWN      (1u << 12)
#define PHAL_BTN_DPAD_LEFT      (1u << 13)
#define PHAL_BTN_DPAD_RIGHT     (1u << 14)

/* Sticks are in [-1, 1] with +x right and +y down. Triggers are in [0, 1]. */
#define PHAL_AXIS_LEFT_X        0
#define PHAL_AXIS_LEFT_Y        1
#define PHAL_AXIS_RIGHT_X       2
#define PHAL_AXIS_RIGHT_Y       3
#define PHAL_AXIS_LEFT_TRIGGER  4
#define PHAL_AXIS_RIGHT_TRIGGER 5
#define PHAL_AXIS_COUNT         6

#define PHAL_PAD_GAMEPAD  0u
#define PHAL_PAD_KEYBOARD 1u
#define PHAL_PAD_TOUCH    2u

typedef struct phal_pad {
    uint32_t size;      /* set by the caller */
    uint32_t connected; /* 0 or 1; every other field is 0 when not connected */
    uint32_t source;    /* PHAL_PAD_* */
    uint32_t buttons;   /* PHAL_BTN_* bits */
    float axes[PHAL_AXIS_COUNT];
} phal_pad;

/* ---- The host API ---- */
typedef struct phal_api {
    uint32_t abi_version; /* PHAL_ABI_VERSION the host was built with */
    uint32_t size;        /* sizeof(phal_api) the host was built with */

    /* Logging and time. Any thread. Each log call is one logcat entry on Android (line breaks
     * kept; logcat cuts entries at about 4 KB) and one stderr line on Linux (line breaks
     * written as \n and \r). A level outside PHAL_LOG_DEBUG..PHAL_LOG_ERROR logs as ERROR;
     * NULL logs "(null)". phal_logf below cuts messages at 512 bytes. */
    void (*log)(int32_t level, const char* message);
    uint64_t (*time_ns)(void);     /* monotonic clock in nanoseconds, from an arbitrary start */
    void (*sleep_ns)(uint64_t ns); /* sleeps at least ns, even if a signal interrupts it */

    /* Files. Any thread; one phal_file may be used from several threads at once. */
    int (*file_open)(int32_t root, const char* path, uint32_t flags, phal_file** out);
    /* Positional I/O. Return bytes transferred (fewer only at end of file), or PHAL_ERR_*. */
    int64_t (*file_read_at)(phal_file* f, uint64_t offset, void* buf, uint64_t size);
    int64_t (*file_write_at)(phal_file* f, uint64_t offset, const void* buf, uint64_t size);
    int64_t (*file_size)(phal_file* f); /* bytes, or PHAL_ERR_* */
    void (*file_close)(phal_file* f);
    int (*file_remove)(int32_t root, const char* path); /* regular files only */
    /* Makes missing parent directories too; PHAL_OK if it already exists. */
    int (*dir_create)(int32_t root, const char* path);
    int (*dir_list)(int32_t root, const char* path, phal_dir_fn fn, void* user);

    /* Threads. Any thread. The host classes the device's online cores once: LITTLE is the
     * slowest group, BIG every faster one; if they all run at one speed, or it can't tell,
     * every core is both. No class is empty. PHAL_CORE_ANY means every online core. The
     * system may let the app use only some cores (on Android this follows the app's state);
     * a pin then covers the class's cores it may use. On older kernels a later change of
     * those cores can reset a thread's pin to all of them. */
    /* NULL or "" keeps the creator's name; longer than 15 bytes, it is cut at a UTF-8
     * character boundary. The new thread pins itself to `core` before fn runs; if none of
     * those cores is usable, it logs a warning and keeps its creator's cores. */
    int (*thread_create)(phal_thread_fn fn, void* user, const char* name, int32_t core, phal_thread** out);
    /* Waits, then frees t; once per thread. From t itself: PHAL_ERR_STATE, t not freed. */
    int (*thread_join)(phal_thread* t);
    /* Pins the calling thread to PHAL_CORE_*; PHAL_ERR_UNSUPPORTED if none of those cores is
     * usable now. */
    int (*thread_pin_current)(int32_t core);
    /* The device's online cores of that kind, usable now or not; 0 for an unknown kind. */
    uint32_t (*cpu_count)(int32_t core);

    /* Fibers. A fiber from fiber_create may be resumed on any thread that has called
     * fiber_from_thread; a thread's own fiber only on that thread. Hand a fiber to another
     * thread only once it has switched away, e.g. from the fiber it switched to: until then
     * it counts as running. A new fiber starts with the default floating-point control state
     * (round to nearest, exceptions masked); each fiber keeps its own. On AArch64 all fibers
     * share the thread's x18 (and so Android's shadow call stack): don't switch from inside a
     * callback that a platform library is running, and don't build code that includes this
     * header with -fsanitize=shadow-call-stack (it refuses to compile). Misuse logs an error
     * and aborts: switching before fiber_from_thread, to
     * NULL, to a fiber running on another thread or to another thread's own fiber, or
     * destroying a running fiber. */
    /* Call before the thread's first switch; calling again returns the same fiber. The thread
     * must be back on this fiber when it exits. */
    int (*fiber_from_thread)(phal_fiber** out);
    /* stack_size 0 means 256 KiB; it is rounded up to whole pages, plus a guard page. */
    int (*fiber_create)(size_t stack_size, phal_fiber_fn fn, void* user, phal_fiber** out);
    void (*fiber_switch)(phal_fiber* to);
    phal_fiber* (*fiber_current)(void); /* NULL before fiber_from_thread */
    /* Not a running fiber, except the calling thread's own: destroying that one makes the
     * thread a plain thread again (fiber_current returns NULL). A thread's own fiber can only
     * be destroyed that way, by its thread while it runs. No other call may use f during or
     * after this one, on any thread. */
    void (*fiber_destroy)(phal_fiber* f);

    /* Video. Frame thread only, except video_vulkan and video_queue_submit (any thread). */
    const phal_vulkan* (*video_vulkan)(void);
    int (*video_configure)(uint32_t width, uint32_t height); /* frame image size; between frames */
    int (*video_begin_frame)(phal_frame* out); /* waits until the frame image is free */
    /* Submits cmds (at least one) for this frame on the host's queue, then presents. */
    int (*video_end_frame)(const VkCommandBuffer* cmds, uint32_t count);
    /* Any other work on the host's queue: uploads, compute. The host serialises the queue. */
    int (*video_queue_submit)(const VkSubmitInfo* submits, uint32_t count, VkFence fence);

    /* Audio. audio_queue and audio_queued_frames from any one thread at a time. */
    int (*audio_open)(uint32_t sample_rate, uint32_t channels); /* channels 1 or 2 */
    int (*audio_queue)(const float* samples, uint32_t frames);
    uint32_t (*audio_queued_frames)(void); /* frames queued but not yet played */
    void (*audio_close)(void);

    /* Input. Frame thread. The state is a snapshot the host takes before each run_frame. */
    int (*input_pad)(uint32_t index, phal_pad* out); /* index < PHAL_MAX_PADS */
} phal_api;

/* True if the host's phal_api has `member` (it may be older than this header). */
#define PHAL_HAS(api, member) \
    (offsetof(phal_api, member) + sizeof(((phal_api*)0)->member) <= (api)->size)

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
static inline void phal_logf(const phal_api* api, int32_t level, const char* fmt, ...)
{
    char message[512]; /* longer messages are cut */
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof message, fmt, args);
    va_end(args);
    api->log(level, message);
}

#ifdef __cplusplus
}
#endif

#endif /* ANQA_PHAL_H */
