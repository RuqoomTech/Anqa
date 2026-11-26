// Synthetic PS1 discs built in memory for the tests (#81, #87), never game data: raw data
// and audio sectors, an ISO9660 volume with SYSTEM.CNF and a boot EXE, and files that a
// Disc opens through Opener.
#pragma once

#include "check.h"
#include "disc/boot.h"
#include "disc/cue.h"
#include "disc/disc.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace anqa::ps1::synth {

using Bytes = std::vector<uint8_t>;

inline uint8_t bcd(unsigned v) { return static_cast<uint8_t>(v / 10 << 4 | v % 10); }

inline void put16(uint8_t* p, uint16_t v) { p[0] = v & 0xFF, p[1] = v >> 8, p[2] = v >> 8, p[3] = v & 0xFF; }  // both-endian
inline void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> 8 * i), p[7 - i] = static_cast<uint8_t>(v >> 8 * i);
}
inline void le32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> 8 * i); }

// A raw Mode 2 Form 1 sector (or Form 2, or Mode 1) holding `user` at disc LBA `lba`.
inline Bytes data_sector(uint32_t lba, const uint8_t* user, int mode = 2, bool form2 = false) {
    Bytes s(kRawSectorBytes, 0);
    s[0] = 0;
    std::memset(&s[1], 0xFF, 10);
    const Msf m = lba_to_msf(lba);
    s[12] = bcd(m.m), s[13] = bcd(m.s), s[14] = bcd(m.f), s[15] = static_cast<uint8_t>(mode);
    if (mode == 1) {
        std::memcpy(&s[16], user, kDataBytes);
    } else {
        const uint8_t sub = form2 ? 0x20 : 0x08;
        s[16] = s[20] = 0, s[17] = s[21] = 0, s[18] = s[22] = sub, s[19] = s[23] = 0;
        std::memcpy(&s[24], user, kDataBytes);
    }
    return s;
}

// An audio sector whose every byte says which track and sector it is.
inline Bytes audio_sector(int track, uint32_t n) {
    Bytes s(kRawSectorBytes);
    for (size_t i = 0; i < s.size(); i++) s[i] = static_cast<uint8_t>(track * 16 + n + i);
    return s;
}

// Builds the ISO9660 volume, sector by sector, as 2048-byte user data.
struct IsoBuilder {
    std::vector<Bytes> sectors;
    IsoBuilder() : sectors(40, Bytes(kDataBytes, 0)) {}

    static void record(Bytes& sec, size_t& off, const std::string& name, uint32_t lba, uint32_t size, bool dir) {
        const size_t len = (33 + name.size() + 1) & ~size_t{1};
        if (off + len > kDataBytes) std::abort();  // records never cross a sector
        uint8_t* r = &sec[off];
        r[0] = static_cast<uint8_t>(len);
        put32(r + 2, lba);
        put32(r + 10, size);
        r[25] = dir ? 0x02 : 0;
        put16(r + 28, 1);
        r[32] = static_cast<uint8_t>(name.size());
        std::memcpy(r + 33, name.data(), name.size());
        off += len;
    }

    // Root at 18-19, SUB at 20, SYSTEM.CNF at 21, BIG.BIN at 22-24, BOOT.EXE at 25-26.
    void build(const std::string& cnf, const Bytes& exe, int fillers = 40) {
        Bytes& pvd = sectors[16];
        pvd[0] = 1;
        std::memcpy(&pvd[1], "CD001", 5);
        pvd[6] = 1;
        put16(&pvd[128], 2048);
        size_t off = 156;
        record(pvd, off, std::string(1, '\0'), 18, 2 * kDataBytes, true);
        Bytes& term = sectors[17];
        term[0] = 255;
        std::memcpy(&term[1], "CD001", 5);

        size_t r = 0;
        record(sectors[18], r, std::string(1, '\0'), 18, 2 * kDataBytes, true);
        record(sectors[18], r, std::string(1, '\1'), 18, 2 * kDataBytes, true);
        if (!cnf.empty()) record(sectors[18], r, "SYSTEM.CNF;1", 21, static_cast<uint32_t>(cnf.size()), false);
        record(sectors[18], r, "SUB", 20, kDataBytes, true);
        for (int i = 0; i < fillers; i++) {  // fill the first sector so BOOT.EXE lands in the second
            char name[16];
            std::snprintf(name, sizeof name, "F%02d.BIN;1", i);
            record(sectors[18], r, name, 21, 1, false);
        }
        size_t r2 = 0;
        record(sectors[19], r2, "BOOT.EXE;1", 25, static_cast<uint32_t>(exe.size()), false);

        size_t s = 0;
        record(sectors[20], s, std::string(1, '\0'), 20, kDataBytes, true);
        record(sectors[20], s, std::string(1, '\1'), 18, 2 * kDataBytes, true);
        record(sectors[20], s, "BIG.BIN;1", 22, 5000, false);

        std::memcpy(sectors[21].data(), cnf.data(), cnf.size());
        for (uint32_t i = 0; i < 3 * kDataBytes; i++) sectors[22 + i / kDataBytes][i % kDataBytes] = static_cast<uint8_t>(i * 7);
        for (size_t i = 0; i < exe.size(); i++) sectors[25 + i / kDataBytes][i % kDataBytes] = exe[i];
    }

    Bytes raw_track() const {
        Bytes out;
        for (uint32_t lba = 0; lba < sectors.size(); lba++) {
            const Bytes s = data_sector(lba, sectors[lba].data());
            out.insert(out.end(), s.begin(), s.end());
        }
        return out;
    }
};

inline Bytes make_exe(uint32_t pc = 0x80010000, uint32_t addr = 0x80010000, uint32_t size = 0x800) {
    Bytes e(kExeHeaderBytes + size, 0);
    std::memcpy(e.data(), "PS-X EXE", 8);
    le32(&e[0x10], pc);
    le32(&e[0x14], 0x1234);
    le32(&e[0x18], addr);
    le32(&e[0x1C], size);
    le32(&e[0x28], 0x80020000);
    le32(&e[0x2C], 0x100);
    le32(&e[0x30], 0x801FFFF0);
    return e;
}

class MemSource : public Source {
public:
    explicit MemSource(const Bytes* b) : b_(b) {}
    uint64_t size() const override { return b_->size(); }
    bool read(uint64_t offset, void* buf, size_t size) override {
        if (offset > b_->size() || size > b_->size() - offset) return false;
        std::memcpy(buf, b_->data() + offset, size);
        return true;
    }

private:
    const Bytes* b_;
};

struct Files {
    std::map<std::string, Bytes> bytes;
    Opener opener() {
        return [this](const std::string& name, std::string* err) -> std::unique_ptr<Source> {
            auto it = bytes.find(name);
            if (it == bytes.end()) {
                *err = name + ": no such file";
                return nullptr;
            }
            return std::make_unique<MemSource>(&it->second);
        };
    }
};

inline Bytes audio_file(int track, uint32_t sectors) {
    Bytes out;
    for (uint32_t n = 0; n < sectors; n++) {
        const Bytes s = audio_sector(track, n);
        out.insert(out.end(), s.begin(), s.end());
    }
    return out;
}

// The disc of `cue_text` over `files`, which must outlive it; nullptr (and a message) if
// it doesn't open.
inline std::unique_ptr<Disc> open_disc(Files& files, const std::string& cue_text) {
    std::string err;
    const auto cue = parse_cue(cue_text, &err);
    auto disc = cue ? Disc::open(*cue, files.opener(), &err) : nullptr;
    if (!disc) std::fprintf(stderr, "synthetic disc: %s\n", err.c_str());
    return disc;
}

}  // namespace anqa::ps1::synth
