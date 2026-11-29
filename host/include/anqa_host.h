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

/* What an opener gives phal for one path: a whole file, or an entry in a zip archive (ADR 0020). */
#define ANQA_FILE_WHOLE    0u /* the whole of fd */
#define ANQA_FILE_STORED   1u /* a stored zip entry: `size` bytes at `offset` in fd */
#define ANQA_FILE_DEFLATED 2u /* a deflated zip entry: `packed_size` bytes of raw deflate at
                               * `offset` in fd, `size` bytes once inflated */
typedef struct anqa_root_file {
    int32_t fd;
    uint32_t kind; /* ANQA_FILE_* */
    uint64_t offset;
    uint64_t packed_size;
    uint64_t size;
} anqa_root_file;

/* Opens `path` (already checked as phal paths are, never "" or with "..") in a root set with
 * anqa_host_set_root_opener. Returns PHAL_OK with *out filled in, and phal then owns and closes
 * out->fd; or a negative PHAL_ERR_*, with no fd left open. phal refuses, and closes, an fd that
 * isn't a regular file open for reading (a directory with PHAL_ERR_INVALID, anything else with
 * PHAL_ERR_DENIED), an entry that doesn't fit in its file (PHAL_ERR_IO), an unknown kind
 * (PHAL_ERR_INVALID), and a deflated entry in a build without zlib (PHAL_ERR_UNSUPPORTED).
 * Called from whichever thread calls file_open. On Android it calls into Java, which is unsafe on
 * a fiber's stack: runtimes open imports from a thread's own stack (e.g. in rt_plugin.init),
 * never from a fiber. */
typedef int (*anqa_root_open_fn)(void* user, const char* path, anqa_root_file* out);
/* Makes a read-only root (PHAL_ROOT_DATA or PHAL_ROOT_IMPORTS) whose files come from fn
 * instead of a directory: on Android, the user's own documents (ADR 0019). dir_list on it
 * returns PHAL_ERR_UNSUPPORTED. It replaces the root's directory and anqa_host_set_root
 * replaces it; a NULL fn unsets the root. Same timing rules as anqa_host_set_root. Returns
 * PHAL_OK or PHAL_ERR_INVALID (another root). */
int anqa_host_set_root_opener(int32_t root, anqa_root_open_fn fn, void* user);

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

/* ---- Audio ----
 * Starts SDL's audio subsystem, from the main thread as SDL requires, before the plugin runs
 * (before rt_plugin.init). Until then phal audio_open refuses with PHAL_ERR_STATE; after it,
 * the plugin opens and closes its stream from any thread. Returns PHAL_OK, PHAL_ERR_STATE
 * (already started) or PHAL_ERR_UNSUPPORTED (no audio driver). */
int anqa_host_audio_start(void);
/* Closes the plugin's stream if it left one open, then stops the subsystem. Main thread, after
 * rt_plugin.shutdown. Does nothing if audio isn't started. */
void anqa_host_audio_stop(void);

/* ---- Input ----
 * Starts SDL's gamepad support, from the main thread as SDL requires, before the plugin runs.
 * Pads: slot 0 is the keyboard, always connected (keys by position: arrows = D-pad, Z X A S =
 * south east west north, Q W = left and right shoulder, Enter = start, Backspace = select;
 * keys only arrive through a video window, so headless it never presses anything).
 * Each gamepad takes the lowest free slot from 1 and keeps it until it disconnects. Until
 * input starts, phal input_pad refuses with PHAL_ERR_STATE. Returns PHAL_OK, PHAL_ERR_STATE
 * (already started) or PHAL_ERR_UNSUPPORTED. */
int anqa_host_input_start(void);
/* Closes every gamepad and stops SDL's gamepad support. Main thread, after rt_plugin.shutdown.
 * Does nothing if input isn't started. */
void anqa_host_input_stop(void);
/* The touch overlay's buttons held now (PHAL_BTN_* bits; 0 when no finger is on one), from
 * any thread, e.g. Android's UI thread (#44). The next anqa_host_pump applies it. On its first
 * press the overlay becomes a PHAL_PAD_TOUCH pad in the lowest free slot from 1, like a
 * gamepad, and keeps that slot until input stops. Ignored while input isn't started, and when
 * every slot is taken. A press and release between two pumps is not seen. */
void anqa_host_input_touch(uint32_t buttons);

/* ---- Events ----
 * Handles every pending SDL event between frames, on the main thread (the frame thread): the
 * window's (resize, minimise) and input (keys, gamepad buttons and sticks, gamepads connecting
 * and disconnecting), then takes the input snapshot that input_pad returns until the next
 * call. Call it before each rt_plugin.run_frame. Returns 1 once the user has asked to quit
 * (closed the window, or the system's quit), from then on until video or input starts again;
 * else 0. PHAL_ERR_STATE if neither a video window nor input is started. */
int anqa_host_pump(void);

/* ---- Video ----
 * Until video starts, the phal video calls refuse with PHAL_ERR_STATE and video_vulkan
 * returns NULL. Start and stop only while no plugin is running (before rt_plugin.init, after
 * rt_plugin.shutdown). */

/* Starts video without a window (tests, CI, anqa_run --headless): a Vulkan 1.1 instance and
 * a device on the first GPU with a graphics queue. Each frame is copied back to memory at
 * video_end_frame, which waits for the GPU. Debug builds turn on the Khronos validation layer
 * when it is installed. Returns PHAL_OK, PHAL_ERR_UNSUPPORTED (no Vulkan loader or no
 * Vulkan 1.1 device), PHAL_ERR_STATE (already started) or PHAL_ERR_NO_MEMORY. */
int anqa_host_video_start_headless(void);
/* Starts video in a resizable SDL window of width x height (SDL window units, so the pixel
 * size may differ on high-DPI screens), as start_headless does, on a device that can present
 * to it. Each video_end_frame also scales the frame to fit the window, keeping its aspect
 * ratio with black bars, and presents it with vsync (FIFO). A resized window gets a new
 * swapchain at the next frame; while minimised, frames render but aren't shown. A swapchain
 * or present error is logged and likewise only leaves that frame unshown (the swapchain is
 * rebuilt at the next frame): video_end_frame reports only device loss from the window. Call it,
 * anqa_host_pump and stop from the thread that runs frames, which must be the main thread for
 * SDL. Returns as start_headless, plus PHAL_ERR_INVALID (NULL title or a 0 size) and
 * PHAL_ERR_UNSUPPORTED when SDL can't open a Vulkan window (no display). */
int anqa_host_video_start_window(const char* title, uint32_t width, uint32_t height);
/* Waits for the GPU and destroys every video object, and the window. Does nothing if video
 * isn't started. */
void anqa_host_video_stop(void);

typedef struct anqa_video_info {
    char device_name[256]; /* VkPhysicalDeviceProperties.deviceName */
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t driver_version; /* as the driver encodes it; Mesa uses VK_MAKE_VERSION */
    uint32_t api_version;    /* the device's */
    uint32_t validation;     /* 1 if the validation layer is on */
    uint64_t validation_errors; /* errors the layer or loader reported since the process started */
    uint32_t window_width;   /* the swapchain's size in pixels; 0 headless or while minimised */
    uint32_t window_height;
    uint64_t presents;       /* frames presented since video started */
    uint32_t frame_width;    /* the last finished frame's size, what read_frame copies; 0 if */
    uint32_t frame_height;   /* there is none since the last video_configure */
    uint32_t refresh_mhz;    /* the window's display refresh rate in mHz; 0 headless or unknown */
} anqa_video_info;
/* The device in use, and the window's state after the last frame. Frame thread: the window
 * fields change during video_end_frame. Returns PHAL_OK, PHAL_ERR_INVALID (NULL) or
 * PHAL_ERR_STATE (not started). */
int anqa_host_video_info(anqa_video_info* out);

/* Shows text in the window's top-left corner, white on black, from the next frame on, until
 * another call; NULL or "" hides it (#43: the runner's frame counter). Up to 24 characters
 * from "0123456789 .FPS". It is drawn on the window only, never into the frame read_frame
 * copies; headless, it's kept but never drawn. Frame thread. Returns PHAL_OK, PHAL_ERR_INVALID
 * (a character outside the set, or too long) or PHAL_ERR_STATE (video not started). */
int anqa_host_video_overlay(const char* text);

/* Copies the last frame video_end_frame finished: RGBA8 rows, top to bottom, no padding, so
 * size must be exactly width * height * 4. Frame thread. Returns PHAL_OK, PHAL_ERR_INVALID or
 * PHAL_ERR_STATE (not started, or no frame since the last video_configure). */
int anqa_host_video_read_frame(void* rgba, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* ANQA_HOST_H */
