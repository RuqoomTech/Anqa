#include "disc/disc.h"

#include <algorithm>
#include <cstring>

namespace anqa::ps1 {

Msf lba_to_msf(uint32_t lba) {
    const uint32_t p = lba + kLeadIn;
    return {static_cast<uint8_t>(p / 4500), static_cast<uint8_t>(p / 75 % 60), static_cast<uint8_t>(p % 75)};
}

std::optional<uint32_t> msf_to_lba(Msf msf) {
    if (msf.m > 99 || msf.s > 59 || msf.f > 74) return std::nullopt;
    const uint32_t p = (msf.m * 60u + msf.s) * 75u + msf.f;
    if (p < kLeadIn) return std::nullopt;
    return p - kLeadIn;
}

std::unique_ptr<Disc> Disc::open(const Cue& cue, const Opener& open, std::string* err) {
    // parse_cue guarantees these; a Cue built some other way is checked here.
    for (const CueTrack& t : cue.tracks) {
        if (t.indexes.empty() || t.file >= cue.files.size()) {
            *err = "track " + std::to_string(t.number) + " has no INDEX or no FILE";
            return nullptr;
        }
    }
    auto disc = std::unique_ptr<Disc>(new Disc());
    uint32_t cursor = 0;
    auto emit = [&](uint32_t count, int file, uint32_t first) {
        if (count) disc->extents_.push_back({cursor, count, file, first});
        cursor += count;
    };
    for (size_t f = 0; f < cue.files.size(); f++) {
        const std::string& name = cue.files[f];
        std::unique_ptr<Source> src = open(name, err);
        if (!src) return nullptr;
        const uint64_t bytes = src->size();
        if (bytes == 0 || bytes % kRawSectorBytes) {
            *err = name + ": " + std::to_string(bytes) + " bytes, not a whole number of 2352-byte sectors";
            return nullptr;
        }
        if (bytes / kRawSectorBytes > kMaxSectors) {
            *err = name + ": larger than a CD";
            return nullptr;
        }
        const auto file_sectors = static_cast<uint32_t>(bytes / kRawSectorBytes);
        disc->files_.push_back(std::move(src));
        disc->names_.push_back(name);

        std::vector<const CueTrack*> in_file;
        for (const CueTrack& t : cue.tracks) {
            if (t.file == f) in_file.push_back(&t);
        }
        for (size_t k = 0; k < in_file.size(); k++) {
            const CueTrack& t = *in_file[k];
            const uint32_t first = t.indexes.front().frame;
            const uint32_t piece_end = k + 1 < in_file.size() ? in_file[k + 1]->indexes.front().frame : file_sectors;
            if (t.indexes.back().frame >= piece_end) {
                *err = name + ": track " + std::to_string(t.number) + " has no sectors after its last INDEX";
                return nullptr;
            }
            Track out{t.number, t.type, cursor, 0, 0};
            if (k == 0) emit(first, static_cast<int>(f), 0);  // file sectors before the first INDEX
            emit(t.pregap, -1, 0);
            const uint32_t data_lba = cursor;
            for (const CueIndex& i : t.indexes) {
                if (i.number == 1) out.start = data_lba + (i.frame - first);
            }
            emit(piece_end - first, static_cast<int>(f), first);
            emit(t.postgap, -1, 0);
            out.end = cursor;
            if (cursor > kMaxSectors) {
                *err = "disc longer than 99:59:74";
                return nullptr;
            }
            disc->tracks_.push_back(out);
        }
    }
    disc->sectors_ = cursor;
    return disc;
}

const Track* Disc::track_at(uint32_t lba) const {
    for (const Track& t : tracks_) {
        if (lba >= t.pregap_start && lba < t.end) return &t;
    }
    return nullptr;
}

bool Disc::read_raw(uint32_t lba, uint8_t* out, std::string* err) {
    if (lba >= sectors_) {
        *err = "LBA " + std::to_string(lba) + " past the end of the disc (" + std::to_string(sectors_) + " sectors)";
        return false;
    }
    auto it = std::upper_bound(extents_.begin(), extents_.end(), lba,
                               [](uint32_t l, const Extent& e) { return l < e.lba; });
    const Extent& e = *(it - 1);  // extents cover [0, sectors_) without gaps
    if (e.file < 0) {
        std::memset(out, 0, kRawSectorBytes);
        return true;
    }
    const uint64_t offset = static_cast<uint64_t>(e.first + (lba - e.lba)) * kRawSectorBytes;
    if (!files_[e.file]->read(offset, out, kRawSectorBytes)) {
        *err = names_[e.file] + ": read failed at byte " + std::to_string(offset);
        return false;
    }
    return true;
}

bool Disc::read_data(uint32_t lba, uint8_t* out, std::string* err) {
    const Track* t = track_at(lba);
    if (t && t->type == TrackType::Audio) {
        *err = "LBA " + std::to_string(lba) + " is in audio track " + std::to_string(t->number);
        return false;
    }
    uint8_t raw[kRawSectorBytes];
    if (!read_raw(lba, raw, err)) return false;
    static const uint8_t sync[12] = {0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    if (std::memcmp(raw, sync, sizeof sync) != 0) {
        *err = "LBA " + std::to_string(lba) + ": no data sector sync pattern";
        return false;
    }
    const uint8_t mode = raw[15];
    if (mode == 1) {
        std::memcpy(out, raw + 16, kDataBytes);
    } else if (mode == 2) {
        if (raw[18] & 0x20) {  // subheader submode bit 5: Form 2 (2324 bytes, no ECC)
            *err = "LBA " + std::to_string(lba) + ": a Mode 2 Form 2 sector, not 2048-byte data";
            return false;
        }
        std::memcpy(out, raw + 24, kDataBytes);
    } else {
        *err = "LBA " + std::to_string(lba) + ": sector mode " + std::to_string(mode);
        return false;
    }
    return true;
}

}  // namespace anqa::ps1
