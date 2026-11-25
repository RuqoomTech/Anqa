// A PS1 disc from a CUE sheet and its BIN files (#81): the files laid end to end as one
// address space of raw 2352-byte sectors. Pure code: files come through Source.
#pragma once

#include "disc/cue.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace anqa::ps1 {

constexpr uint32_t kRawSectorBytes = 2352;
constexpr uint32_t kDataBytes = 2048;
constexpr uint32_t kLeadIn = 150;  // 00:02:00 before LBA 0
constexpr uint32_t kMaxSectors = 100 * 60 * 75 - kLeadIn;  // the last MSF is 99:59:74

// One BIN file. read() reads exactly `size` bytes or fails.
class Source {
public:
    virtual ~Source() = default;
    virtual uint64_t size() const = 0;
    virtual bool read(uint64_t offset, void* buf, size_t size) = 0;
};

// Opens a FILE named in the cue sheet (a plain sibling name, see is_plain_name). Returns
// nullptr and sets *err on failure.
using Opener = std::function<std::unique_ptr<Source>(const std::string& name, std::string* err)>;

struct Msf {
    uint8_t m, s, f;
    bool operator==(const Msf&) const = default;
};
Msf lba_to_msf(uint32_t lba);               // LBA 0 is 00:02:00
std::optional<uint32_t> msf_to_lba(Msf msf);  // nullopt inside the lead-in or out of range

struct Track {
    int number;
    TrackType type;
    uint32_t pregap_start;  // first sector of INDEX 00 or PREGAP; == start if neither
    uint32_t start;         // INDEX 01
    uint32_t end;           // one past the track's last sector (its POSTGAP included)
};

class Disc {
public:
    // Opens every FILE through `open`. Each must be a whole number of raw sectors. The Cue
    // should come from parse_cue; a track without indexes or a FILE is refused.
    static std::unique_ptr<Disc> open(const Cue& cue, const Opener& open, std::string* err);

    const std::vector<Track>& tracks() const { return tracks_; }
    uint32_t sectors() const { return sectors_; }
    const Track* track_at(uint32_t lba) const;  // nullptr past the end

    // All 2352 bytes. PREGAP and POSTGAP sectors read as zeros.
    bool read_raw(uint32_t lba, uint8_t* out, std::string* err);
    // The 2048 user bytes of a Mode 1 or Mode 2 Form 1 sector, after checking the sync
    // pattern and the mode byte.
    bool read_data(uint32_t lba, uint8_t* out, std::string* err);

private:
    struct Extent {
        uint32_t lba, count;
        int file;          // -1: zeros (PREGAP, POSTGAP)
        uint32_t first;    // first sector in the file
    };
    std::vector<std::unique_ptr<Source>> files_;
    std::vector<std::string> names_;
    std::vector<Extent> extents_;
    std::vector<Track> tracks_;
    uint32_t sectors_ = 0;
};

}  // namespace anqa::ps1
