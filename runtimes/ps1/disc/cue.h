// CUE sheet parsing for PS1 dumps (#81). Pure code: no file access.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace anqa::ps1 {

enum class TrackType { Mode1, Mode2, Audio };  // all 2352-byte raw sectors

struct CueIndex {
    int number;       // 0 to 99
    uint32_t frame;   // sectors from the start of the track's FILE
};

struct CueTrack {
    int number;       // 1 to 99, consecutive
    TrackType type;
    size_t file;      // index into Cue::files
    std::vector<CueIndex> indexes;  // ascending; always has INDEX 01
    uint32_t pregap = 0;   // PREGAP: silence not in the file, in sectors
    uint32_t postgap = 0;  // POSTGAP
};

struct Cue {
    std::vector<std::string> files;  // plain names, siblings of the CUE
    std::vector<CueTrack> tracks;
};

// The text of a .cue file. On failure returns nullopt and sets *err to "line N: ...".
std::optional<Cue> parse_cue(std::string_view text, std::string* err);

// mm:ss:ff as sectors (75 per second), or nullopt if malformed or out of range.
std::optional<uint32_t> parse_msf(std::string_view text);

// A FILE name the reader accepts: not empty, no path separators, no "." or "..", no
// control characters.
bool is_plain_name(std::string_view name);

const char* track_type_name(TrackType type);

}  // namespace anqa::ps1
