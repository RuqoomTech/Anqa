// The host's phal_api table: right version and size, every entry set, placeholders refuse.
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

    // Placeholders refuse cleanly and clear out-parameters.
    static char sentinel;  // any non-NULL address
    phal_file* file = reinterpret_cast<phal_file*>(&sentinel);
    CHECK_EQ(api->file_open(PHAL_ROOT_SAVES, "a.sav", PHAL_OPEN_READ, &file), PHAL_ERR_UNSUPPORTED);
    CHECK(file == nullptr);
    phal_thread* thread = reinterpret_cast<phal_thread*>(&sentinel);
    CHECK_EQ(api->thread_create(nullptr, nullptr, "t", PHAL_CORE_ANY, &thread), PHAL_ERR_UNSUPPORTED);
    CHECK(thread == nullptr);
    CHECK_EQ(api->video_begin_frame(nullptr), PHAL_ERR_UNSUPPORTED);
    CHECK_EQ(api->audio_open(48000, 2), PHAL_ERR_UNSUPPORTED);
    CHECK_EQ(api->input_pad(0, nullptr), PHAL_ERR_UNSUPPORTED);
    CHECK(api->video_vulkan() == nullptr);
    CHECK(api->fiber_current() == nullptr);
    api->log(PHAL_LOG_INFO, "dropped until #26");

    return check_result();
}
