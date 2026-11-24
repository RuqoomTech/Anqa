// The host's phal_api table: right version and size, every entry set, and each group refuses
// bad calls cleanly before it is started (details in each group's own test).
#include "anqa_host.h"
#include "check.h"

#include <cstddef>
#include <cstring>

int main() {
    const phal_api* api = anqa_host_api();
    CHECK(api != nullptr);
    if (!api) return check_result();
    CHECK_EQ(api->abi_version, PHAL_ABI_VERSION);
    CHECK_EQ(api->size, sizeof(phal_api));
    CHECK(PHAL_HAS(api, input_pad));

    // No NULL entry, so a plugin can call anything without crashing.
    constexpr std::size_t first = offsetof(phal_api, log);
    constexpr std::size_t entries = (sizeof(phal_api) - first) / sizeof(void*);
    CHECK_EQ(entries, 30u);
    for (std::size_t i = 0; i < entries; ++i) {
        void* entry = nullptr;
        std::memcpy(&entry, reinterpret_cast<const char*>(api) + first + i * sizeof(void*), sizeof entry);
        if (!entry) std::fprintf(stderr, "phal_api entry %zu is NULL\n", i);
        CHECK(entry != nullptr);
    }
    if (check_failures()) return check_result();  // calling a NULL entry below would crash

    // Bad calls refuse cleanly and clear out-parameters.
    static char sentinel;  // any non-NULL address
    phal_file* file = reinterpret_cast<phal_file*>(&sentinel);
    // Files are built (details in files_test); with no root set they refuse with STATE.
    CHECK_EQ(api->file_open(PHAL_ROOT_SAVES, "a.sav", PHAL_OPEN_READ, &file), PHAL_ERR_STATE);
    CHECK(file == nullptr);
    // Threads are built (details in threads_test): a NULL function is refused.
    phal_thread* thread = reinterpret_cast<phal_thread*>(&sentinel);
    CHECK_EQ(api->thread_create(nullptr, nullptr, "t", PHAL_CORE_ANY, &thread), PHAL_ERR_INVALID);
    CHECK(thread == nullptr);
    CHECK(api->cpu_count(PHAL_CORE_ANY) >= 1);
    CHECK_EQ(api->video_begin_frame(nullptr), PHAL_ERR_INVALID);
    CHECK_EQ(api->audio_open(48000, 3), PHAL_ERR_INVALID);  // built (details in audio_test)
    CHECK_EQ(api->input_pad(0, nullptr), PHAL_ERR_INVALID);  // built (details in input_test)

    // Sized outputs: cleared after `size`, never past the caller's size.
    phal_frame frame;
    std::memset(&frame, 0xAB, sizeof frame);
    frame.size = sizeof frame;
    CHECK_EQ(api->video_begin_frame(&frame), PHAL_ERR_STATE);
    CHECK_EQ(frame.size, sizeof frame);
    CHECK_EQ(frame.width, 0u);
    CHECK_EQ(frame.index, 0u);
    phal_pad pad;
    std::memset(&pad, 0xAB, sizeof pad);
    pad.size = sizeof pad;
    CHECK_EQ(api->input_pad(0, &pad), PHAL_ERR_STATE);  // input not started
    CHECK_EQ(pad.size, sizeof pad);
    CHECK_EQ(pad.connected, 0u);
    CHECK_EQ(pad.buttons, 0u);
    CHECK(pad.axes[PHAL_AXIS_COUNT - 1] == 0.0f);
    // An older, shorter caller struct: the bytes past its size are not the host's.
    std::memset(&pad, 0xAB, sizeof pad);
    pad.size = offsetof(phal_pad, buttons);
    CHECK_EQ(api->input_pad(0, &pad), PHAL_ERR_STATE);
    CHECK_EQ(pad.source, 0u);
    CHECK_EQ(pad.buttons, 0xABABABABu);
    CHECK(api->video_vulkan() == nullptr);
    CHECK(api->fiber_current() == nullptr);

    // Built so far (details in time_log_test): the clock runs and log writes a line.
    CHECK(api->time_ns() != 0);
    api->log(PHAL_LOG_INFO, "api_test: log reached through the table");

    return check_result();
}
