// Golden frame hashes (ADR 0008): FNV-1a 64 of a frame's RGBA8 pixels, and the tools/golden/
// file format, shared by anqa_run --golden and the host video tests. Golden files hold
// lavapipe hashes only; compare elsewhere and they won't match.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace golden {

inline uint64_t fnv1a64(const unsigned char* bytes, std::size_t size) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < size; ++i) {
        h ^= bytes[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

// The first line that isn't empty or a # comment, as 16 hex digits; false if the file can't
// be read or has no such line.
inline bool read(const char* path, uint64_t* out) {
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        char* end = nullptr;
        *out = std::strtoull(line.c_str(), &end, 16);
        return line.size() == 16 && end == line.c_str() + line.size();
    }
    return false;
}

// Golden hashes are recorded on lavapipe only (ADR 0008).
inline bool is_lavapipe(const char* device_name) { return std::strncmp(device_name, "llvmpipe", 8) == 0; }

}  // namespace golden
