// The PS1 disc library (#81) on synthetic discs built here in memory, never game data:
//   data.bin   a Mode 2 data track: ISO9660 with SYSTEM.CNF, BOOT.EXE (in the second sector
//              of a two-sector root directory), SUB/BIG.BIN (three sectors)
//   a2.bin     audio track 2: 150 pregap sectors (INDEX 00) and 10 sectors of audio
//   a3.bin     audio track 3, the same with 5 sectors
// laid out like the owner's Ridge Racer CUE (one BIN per track), plus single-BIN, PREGAP
// and POSTGAP sheets, and malformed input of every kind the reader refuses.
#include "check.h"
#include "disc/boot.h"
#include "disc/cue.h"
#include "disc/disc.h"
#include "disc/iso9660.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace anqa::ps1;
using namespace std::literals;

namespace {

using Bytes = std::vector<uint8_t>;

uint8_t bcd(unsigned v) { return static_cast<uint8_t>(v / 10 << 4 | v % 10); }

void put16(uint8_t* p, uint16_t v) { p[0] = v & 0xFF, p[1] = v >> 8, p[2] = v >> 8, p[3] = v & 0xFF; }  // both-endian
void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> 8 * i), p[7 - i] = static_cast<uint8_t>(v >> 8 * i);
}
void le32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> 8 * i); }

// A raw Mode 2 Form 1 sector (or Form 2, or Mode 1) holding `user` at disc LBA `lba`.
Bytes data_sector(uint32_t lba, const uint8_t* user, int mode = 2, bool form2 = false) {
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
Bytes audio_sector(int track, uint32_t n) {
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

Bytes make_exe(uint32_t pc = 0x80010000, uint32_t addr = 0x80010000, uint32_t size = 0x800) {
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

Bytes audio_file(int track, uint32_t sectors) {
    Bytes out;
    for (uint32_t n = 0; n < sectors; n++) {
        const Bytes s = audio_sector(track, n);
        out.insert(out.end(), s.begin(), s.end());
    }
    return out;
}

std::string cue_error(const std::string& text) {
    std::string err;
    CHECK(!parse_cue(text, &err));
    return err;
}

const char* kSplitCue =
    "FILE \"data.bin\" BINARY\r\n"
    "  TRACK 01 MODE2/2352\r\n"
    "    INDEX 01 00:00:00\r\n"
    "FILE \"a2.bin\" BINARY\r\n"
    "  TRACK 02 AUDIO\r\n"
    "    INDEX 00 00:00:00\r\n"
    "    INDEX 01 00:02:00\r\n"
    "FILE \"a3.bin\" BINARY\r\n"
    "  TRACK 03 AUDIO\r\n"
    "    INDEX 00 00:00:00\r\n"
    "    INDEX 01 00:02:00\r\n";

void test_msf() {
    CHECK(lba_to_msf(0) == (Msf{0, 2, 0}));
    CHECK(lba_to_msf(74) == (Msf{0, 2, 74}));
    CHECK(lba_to_msf(75) == (Msf{0, 3, 0}));
    CHECK(lba_to_msf(4350) == (Msf{1, 0, 0}));
    CHECK(lba_to_msf(kMaxSectors - 1) == (Msf{99, 59, 74}));
    CHECK_EQ(*msf_to_lba({0, 2, 0}), 0u);
    CHECK_EQ(*msf_to_lba({99, 59, 74}), kMaxSectors - 1);
    CHECK(!msf_to_lba({0, 1, 74}));  // in the lead-in
    CHECK(!msf_to_lba({0, 60, 0}));
    CHECK(!msf_to_lba({0, 2, 75}));
    for (uint32_t lba : {0u, 1u, 149u, 150u, 4499u, 300000u, kMaxSectors - 1}) CHECK_EQ(*msf_to_lba(lba_to_msf(lba)), lba);
    CHECK_EQ(*parse_msf("01:02:03"), (60u + 2) * 75 + 3);
    CHECK(!parse_msf("00:60:00"));
    CHECK(!parse_msf("00:00:75"));
    CHECK(!parse_msf("0:0:0"));
    CHECK(!parse_msf("aa:00:00"));
}

void test_cue_parsing() {
    std::string err;
    auto cue = parse_cue(kSplitCue, &err);
    CHECK(cue);
    if (!cue) return;
    CHECK_EQ(cue->files.size(), 3u);
    CHECK_EQ(cue->files[1], std::string("a2.bin"));
    CHECK_EQ(cue->tracks.size(), 3u);
    CHECK(cue->tracks[0].type == TrackType::Mode2);
    CHECK(cue->tracks[2].type == TrackType::Audio);
    CHECK_EQ(cue->tracks[2].file, 2u);
    CHECK_EQ(cue->tracks[1].indexes.size(), 2u);
    CHECK_EQ(cue->tracks[1].indexes[1].frame, 150u);

    // Lowercase, unquoted names, information lines, a BOM, PREGAP and POSTGAP.
    cue = parse_cue("\xEF\xBB\xBFREM made by hand\nfile game.bin binary\n track 1 mode1/2352\n  flags DCP\n"
                    "  index 1 00:00:00\n  postgap 00:00:10\n track 2 audio\n  pregap 00:02:00\n  index 1 00:01:00\n", &err);
    CHECK(cue);
    if (cue) {
        CHECK_EQ(cue->files[0], std::string("game.bin"));
        CHECK(cue->tracks[0].type == TrackType::Mode1);
        CHECK_EQ(cue->tracks[0].postgap, 10u);
        CHECK_EQ(cue->tracks[1].pregap, 150u);
        CHECK_EQ(cue->tracks[1].number, 2);
    }

    CHECK_EQ(cue_error(""), std::string("no tracks"));
    CHECK_EQ(cue_error("TRACK 01 AUDIO\n"), std::string("line 1: TRACK before any FILE"));
    CHECK_EQ(cue_error("FILE \"a.bin BINARY\n"), std::string("line 1: unclosed quote"));
    CHECK_EQ(cue_error("FILE \"a.wav\" WAVE\n"), std::string("line 1: FILE type WAVE not supported (only BINARY)"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 MODE2/2336\n"),
             std::string("line 2: track type MODE2/2336 not supported yet (MODE1/2352, MODE2/2352 and AUDIO are)"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 03 AUDIO\n"),
             std::string("line 4: track 3 out of order"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nTRACK 02 AUDIO\n"), std::string("line 3: track 1 has no INDEX"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 00 00:00:00\n"), std::string("track 1 has no INDEX 01"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:10\nINDEX 02 00:00:05\n"),
             std::string("line 4: INDEX goes backwards"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:10\nTRACK 02 AUDIO\nINDEX 01 00:00:05\n"),
             std::string("line 5: INDEX before the previous track's"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 02 00:00:00\n"),
             std::string("line 3: a track's first INDEX must be 00 or 01"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:61:00\n"),
             std::string("line 3: INDEX needs a number and mm:ss:ff"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nPREGAP 00:02:00\n"),
             std::string("line 4: PREGAP after INDEX"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:00 extra\n"),
             std::string("line 3: unexpected text after INDEX"));
    CHECK_EQ(cue_error("FILE a.bin BINARY\nFILE b.bin BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n"),
             std::string("FILE \"a.bin\" has no tracks"));
    CHECK_EQ(cue_error("BOGUS\n"), std::string("line 1: unknown command BOGUS"));
    CHECK_EQ(cue_error(std::string(64 * 1024 + 1, ' ')), std::string("cue sheet larger than 64 KiB"));
    // FILE names are plain siblings: no path, no traversal.
    for (const char* name : {"../x.bin", "sub/x.bin", "c:\\\\x.bin", "..", "."}) {
        const std::string err2 = cue_error(std::string("FILE \"") + name + "\" BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n");
        CHECK(err2.find("must be a plain file name") != std::string::npos);
    }
    CHECK(!is_plain_name(std::string("a\nb")));
    CHECK(is_plain_name("Ridge Racer (USA) (Track 01).bin"));
}

void test_split_disc() {
    IsoBuilder iso;
    iso.build("BOOT = cdrom:\\BOOT.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n", make_exe());
    Files files;
    files.bytes["data.bin"] = iso.raw_track();
    files.bytes["a2.bin"] = audio_file(2, 160);
    files.bytes["a3.bin"] = audio_file(3, 155);
    std::string err;
    auto cue = parse_cue(kSplitCue, &err);
    auto disc = cue ? Disc::open(*cue, files.opener(), &err) : nullptr;
    CHECK(disc);
    if (!disc) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return;
    }
    CHECK_EQ(disc->sectors(), 40u + 160 + 155);
    const auto& t = disc->tracks();
    CHECK_EQ(t.size(), 3u);
    CHECK_EQ(t[0].start, 0u);
    CHECK_EQ(t[0].end, 40u);
    CHECK_EQ(t[1].pregap_start, 40u);
    CHECK_EQ(t[1].start, 190u);
    CHECK_EQ(t[1].end, 200u);
    CHECK_EQ(t[2].pregap_start, 200u);
    CHECK_EQ(t[2].start, 350u);
    CHECK_EQ(t[2].end, 355u);
    CHECK_EQ(disc->track_at(39)->number, 1);
    CHECK_EQ(disc->track_at(40)->number, 2);
    CHECK_EQ(disc->track_at(354)->number, 3);
    CHECK(!disc->track_at(355));

    // Raw sectors come from the right file and offset: the header's MSF says its LBA.
    uint8_t raw[kRawSectorBytes];
    CHECK(disc->read_raw(17, raw, &err));
    CHECK_EQ(raw[12], bcd(0));
    CHECK_EQ(raw[13], bcd(2));
    CHECK_EQ(raw[14], bcd(17));
    CHECK(disc->read_raw(195, raw, &err));
    CHECK(std::memcmp(raw, audio_sector(2, 155).data(), kRawSectorBytes) == 0);
    CHECK(disc->read_raw(354, raw, &err));
    CHECK(std::memcmp(raw, audio_sector(3, 154).data(), kRawSectorBytes) == 0);
    CHECK(!disc->read_raw(355, raw, &err));
    CHECK_EQ(err, std::string("LBA 355 past the end of the disc (355 sectors)"));

    uint8_t data[kDataBytes];
    CHECK(!disc->read_data(195, data, &err));
    CHECK_EQ(err, std::string("LBA 195 is in audio track 2"));

    auto fs = Iso9660::open(*disc, &err);
    CHECK(fs);
    if (!fs) return;
    // Any case, either slash, with or without the version.
    for (const char* path : {"SYSTEM.CNF", "system.cnf;1", "\\SYSTEM.CNF;1", "/System.Cnf"}) {
        const auto e = fs->find(path, &err);
        CHECK(e && e->lba == 21 && !e->directory);
    }
    const auto boot_exe = fs->find("BOOT.EXE", &err);  // in the root directory's second sector
    CHECK(boot_exe && boot_exe->lba == 25);
    const auto big = fs->find("sub\\big.bin", &err);
    CHECK(big && big->size == 5000);
    Bytes bytes;
    CHECK(big && fs->read(*big, 5000, &bytes, &err));
    CHECK_EQ(bytes.size(), 5000u);
    bool same = bytes.size() == 5000;
    for (uint32_t i = 0; same && i < 5000; i++) same = bytes[i] == static_cast<uint8_t>(i * 7);
    CHECK(same);  // spans three sectors
    CHECK(big && !fs->read(*big, 4999, &bytes, &err));
    CHECK_EQ(err, std::string("file of 5000 bytes, more than 4999"));
    const auto sub = fs->find("SUB", &err);
    CHECK(sub && sub->directory);
    CHECK(!fs->find("NOPE.BIN", &err));
    CHECK_EQ(err, std::string("NOPE.BIN not found"));
    CHECK(!fs->find("SUB/NOPE.BIN", &err));
    CHECK_EQ(err, std::string("SUB/NOPE.BIN not found"));
    CHECK(!fs->find("SYSTEM.CNF/X", &err));
    CHECK_EQ(err, std::string("SYSTEM.CNF is not a directory"));
    CHECK(!fs->find("", &err));
    CHECK(!fs->find("A/B/C/D/E/F/G/H/I", &err));
    CHECK_EQ(err, std::string("path deeper than 8 directories"));

    // SYSTEM.CNF to the boot EXE, as the BIOS does.
    const auto cnf_entry = fs->find("SYSTEM.CNF", &err);
    CHECK(cnf_entry && fs->read(*cnf_entry, 4096, &bytes, &err));
    const auto cnf = parse_system_cnf(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &err);
    CHECK(cnf && cnf->boot == "BOOT.EXE;1" && cnf->event == 0x10 && cnf->stack == 0x801FFF00);
    const auto exe_entry = cnf ? fs->find(cnf->boot, &err) : std::nullopt;
    CHECK(exe_entry && fs->read(*exe_entry, 1 << 21, &bytes, &err));
    const auto h = parse_exe(bytes, &err);
    CHECK(h && h->pc == 0x80010000 && h->gp == 0x1234 && h->t_size == 0x800 && h->b_size == 0x100 && h->s_addr == 0x801FFFF0);
}

void test_single_bin_with_gaps() {
    // One BIN: a 20-sector data track, then audio with INDEX 00 at 20 and INDEX 01 at 25, a
    // POSTGAP on track 1 and a PREGAP on track 3 (neither stored in the file).
    IsoBuilder iso;  // only its first 20 sectors are used: enough for raw reads
    Files files;
    Bytes bin = iso.raw_track();
    bin.resize(20 * kRawSectorBytes);
    const Bytes audio = audio_file(9, 15);
    bin.insert(bin.end(), audio.begin(), audio.end());
    files.bytes["one.bin"] = bin;
    std::string err;
    const auto cue = parse_cue("FILE one.bin BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\nPOSTGAP 00:00:03\n"
                               "TRACK 02 AUDIO\nINDEX 00 00:00:20\nINDEX 01 00:00:25\n"
                               "TRACK 03 AUDIO\nPREGAP 00:00:02\nINDEX 01 00:00:30\n", &err);
    auto disc = cue ? Disc::open(*cue, files.opener(), &err) : nullptr;
    CHECK(disc);
    if (!disc) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return;
    }
    const auto& t = disc->tracks();
    CHECK_EQ(t[0].end, 23u);            // 20 sectors + 3 of POSTGAP
    CHECK_EQ(t[1].pregap_start, 23u);   // INDEX 00
    CHECK_EQ(t[1].start, 28u);          // INDEX 01, 5 sectors later
    CHECK_EQ(t[1].end, 33u);
    CHECK_EQ(t[2].pregap_start, 33u);   // PREGAP: 2 sectors of zeros
    CHECK_EQ(t[2].start, 35u);
    CHECK_EQ(t[2].end, 40u);
    CHECK_EQ(disc->sectors(), 40u);
    uint8_t raw[kRawSectorBytes];
    CHECK(disc->read_raw(21, raw, &err));  // POSTGAP
    bool zeros = true;
    for (uint8_t b : raw) zeros &= b == 0;
    CHECK(zeros);
    CHECK(disc->read_raw(23, raw, &err));
    CHECK(std::memcmp(raw, audio_sector(9, 0).data(), kRawSectorBytes) == 0);
    CHECK(disc->read_raw(34, raw, &err));  // PREGAP
    zeros = true;
    for (uint8_t b : raw) zeros &= b == 0;
    CHECK(zeros);
    CHECK(disc->read_raw(35, raw, &err));
    CHECK(std::memcmp(raw, audio_sector(9, 10).data(), kRawSectorBytes) == 0);
}

void test_bad_discs() {
    std::string err;
    const auto cue = parse_cue("FILE x.bin BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n", &err);
    Files files;
    CHECK(!Disc::open(*cue, files.opener(), &err));
    CHECK_EQ(err, std::string("x.bin: no such file"));
    files.bytes["x.bin"] = Bytes(kRawSectorBytes * 2 + 1, 0);
    CHECK(!Disc::open(*cue, files.opener(), &err));
    CHECK_EQ(err, std::string("x.bin: 4705 bytes, not a whole number of 2352-byte sectors"));
    files.bytes["x.bin"] = Bytes();
    CHECK(!Disc::open(*cue, files.opener(), &err));
    const auto late = parse_cue("FILE x.bin BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:05\n", &err);
    files.bytes["x.bin"] = Bytes(kRawSectorBytes * 5, 0);
    CHECK(!Disc::open(*late, files.opener(), &err));
    CHECK_EQ(err, std::string("x.bin: track 1 has no sectors after its last INDEX"));
    Cue hand_made = *cue;  // not from parse_cue: a track with no INDEX
    hand_made.tracks[0].indexes.clear();
    CHECK(!Disc::open(hand_made, files.opener(), &err));
    CHECK_EQ(err, std::string("track 1 has no INDEX or no FILE"));
    hand_made = *cue;
    hand_made.tracks[0].file = 3;
    CHECK(!Disc::open(hand_made, files.opener(), &err));

    // Sector checks: no sync, Form 2, a bad mode byte; Mode 1 data reads.
    uint8_t user[kDataBytes];
    for (uint32_t i = 0; i < kDataBytes; i++) user[i] = static_cast<uint8_t>(i);
    Bytes bin;
    for (const Bytes& s : {data_sector(0, user, 1), data_sector(1, user, 2, true), data_sector(2, user, 0), Bytes(kRawSectorBytes, 0x55)}) {
        bin.insert(bin.end(), s.begin(), s.end());
    }
    files.bytes["x.bin"] = bin;
    auto disc = Disc::open(*cue, files.opener(), &err);
    CHECK(disc);
    if (!disc) return;
    uint8_t out[kDataBytes];
    CHECK(disc->read_data(0, out, &err));
    CHECK(std::memcmp(out, user, kDataBytes) == 0);
    CHECK(!disc->read_data(1, out, &err));
    CHECK_EQ(err, std::string("LBA 1: a Mode 2 Form 2 sector, not 2048-byte data"));
    CHECK(!disc->read_data(2, out, &err));
    CHECK_EQ(err, std::string("LBA 2: sector mode 0"));
    CHECK(!disc->read_data(3, out, &err));
    CHECK_EQ(err, std::string("LBA 3: no data sector sync pattern"));
    CHECK(!Iso9660::open(*disc, &err));  // only 4 sectors: no sector 16
}

// A volume whose directory records are broken in different ways.
std::string iso_error(void (*damage)(IsoBuilder&), const char* path) {
    IsoBuilder iso;
    iso.build("BOOT = cdrom:\\BOOT.EXE;1\n", make_exe());
    damage(iso);
    Files files;
    files.bytes["d.bin"] = iso.raw_track();
    std::string err;
    const auto cue = parse_cue("FILE d.bin BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n", &err);
    auto disc = Disc::open(*cue, files.opener(), &err);
    if (!disc) return "disc: " + err;
    auto fs = Iso9660::open(*disc, &err);
    if (!fs) return err;
    if (fs->find(path, &err)) return "found";
    return err;
}

void test_bad_iso() {
    CHECK_EQ(iso_error([](IsoBuilder& i) { std::memcpy(&i.sectors[16][1], "CD002", 5); }, "X"),
             std::string("ISO9660: no primary volume descriptor"));
    CHECK_EQ(iso_error([](IsoBuilder& i) { put16(&i.sectors[16][128], 512); }, "X"),
             std::string("ISO9660: block size 512, expected 2048"));
    CHECK_EQ(iso_error([](IsoBuilder& i) { i.sectors[16][156 + 25] = 0; }, "X"),
             std::string("ISO9660: bad root directory record"));
    CHECK_EQ(iso_error([](IsoBuilder& i) { put32(&i.sectors[16][156 + 2], 1000); }, "X"),
             std::string("ISO9660: bad root directory record"));  // root outside the disc
    // A record longer than the rest of the sector, and one too short for its name.
    // (The root's first sector holds 1830 bytes of records: ".", "..", SYSTEM.CNF, SUB, 40 fillers.)
    CHECK_EQ(iso_error([](IsoBuilder& i) { i.sectors[18][1830] = 250; }, "BOOT.EXE"),
             std::string("bad directory record in sector 18"));
    CHECK_EQ(iso_error([](IsoBuilder& i) { i.sectors[18][34 + 32] = 200; }, "BOOT.EXE"),
             std::string("bad directory record in sector 18"));
    // An entry pointing past the end of the disc.
    CHECK_EQ(iso_error([](IsoBuilder& i) { put32(&i.sectors[20][34 * 2 + 2], 39); }, "SUB/BIG.BIN"),
             std::string("SUB/BIG.BIN points outside the disc"));
    // A size near 4 GiB must not wrap to a few sectors.
    CHECK_EQ(iso_error([](IsoBuilder& i) { put32(&i.sectors[20][34 * 2 + 10], 0xFFFFFFFF); }, "SUB/BIG.BIN"),
             std::string("SUB/BIG.BIN points outside the disc"));
    // A file split over several records.
    CHECK_EQ(iso_error([](IsoBuilder& i) { i.sectors[20][34 * 2 + 25] |= 0x80; }, "SUB/BIG.BIN"),
             std::string("SUB/BIG.BIN is stored in several extents (not supported)"));
    // A root directory claiming 2 MiB.
    CHECK_EQ(iso_error([](IsoBuilder& i) { put32(&i.sectors[16][156 + 10], 2u << 20); }, "X"),
             std::string("ISO9660: bad root directory record"));
}

void test_system_cnf() {
    std::string err;
    auto c = parse_system_cnf("BOOT=cdrom:SLUS_000.01\n", &err);  // no spaces, no '\', no ";1"
    CHECK(c && c->boot == "SLUS_000.01" && c->tcb == 4 && c->event == 0x10 && c->stack == 0x801FFF00);
    c = parse_system_cnf("  boot =  CDROM:\\DIR\\GAME.EXE;1  arg\r\n tcb=0x8\nevent = 1A\nOTHER = x\n\0\0\0"sv, &err);
    CHECK(c && c->boot == "DIR\\GAME.EXE;1" && c->tcb == 8 && c->event == 0x1A);
    c = parse_system_cnf("", &err);
    CHECK(c && c->boot == "PSX.EXE;1");
    CHECK(!parse_system_cnf("BOOT = host:\\X.EXE\n", &err));
    CHECK_EQ(err, std::string("SYSTEM.CNF line 1: BOOT doesn't start with cdrom:"));
    CHECK(!parse_system_cnf("BOOT = cdrom:\\\n", &err));
    CHECK_EQ(err, std::string("SYSTEM.CNF line 1: BOOT has no file name"));
    CHECK(!parse_system_cnf("\nSTACK = 801FFG00\n", &err));
    CHECK_EQ(err, std::string("SYSTEM.CNF line 2: STACK isn't a hex number"));
    CHECK(!parse_system_cnf("TCB = 123456789\n", &err));
    // Real discs end the file with a DOS end-of-file byte; text after it, and lines without
    // '=', are ignored.
    c = parse_system_cnf("BOOT = cdrom:SCUS-000.00;1\r\nTCB = 4\r\n\x1A" "BOOT = cdrom:NO\r\n", &err);
    CHECK(c && c->boot == "SCUS-000.00;1");
    c = parse_system_cnf("BOOT cdrom:X\nremark\n", &err);
    CHECK(c && c->boot == "PSX.EXE;1");
}

void test_exe_header() {
    std::string err;
    CHECK(parse_exe(make_exe(), &err));
    CHECK(parse_exe(make_exe(0x00010000, 0x00010000), &err));  // KUSEG
    CHECK(parse_exe(make_exe(0xA0010000, 0xA0010000), &err));  // KSEG1
    Bytes e = make_exe();
    e.resize(0x7FF);
    CHECK(!parse_exe(e, &err));
    CHECK_EQ(err, std::string("EXE of 2047 bytes, shorter than its 2048-byte header"));
    e = make_exe();
    e[3] = 'Y';
    CHECK(!parse_exe(e, &err));
    CHECK_EQ(err, std::string("not a PS-X EXE (no magic)"));
    e = make_exe();
    e.resize(0x800 + 0x400);  // size field still says 0x800
    CHECK(!parse_exe(e, &err));
    CHECK_EQ(err, std::string("EXE code size 2048 doesn't fit the file (3072 bytes)"));
    CHECK(!parse_exe(make_exe(0x80010000, 0x801FF800, 0x1000), &err));
    CHECK_EQ(err, std::string("EXE loads 0x1000 bytes at 0x801ff800, outside the 2 MB of RAM"));
    CHECK(!parse_exe(make_exe(0x1F000000, 0x1F000000), &err));  // the expansion region
    CHECK(!parse_exe(make_exe(0xC0010000, 0xC0010000), &err));  // KSEG2
    CHECK(!parse_exe(make_exe(0x80010002), &err));
    CHECK_EQ(err, std::string("EXE entry point isn't word-aligned"));
    CHECK(!parse_exe(make_exe(0x80010000, 0x80010000, 0), &err));
}

}  // namespace

int main() {
    test_msf();
    test_cue_parsing();
    test_split_disc();
    test_single_bin_with_gaps();
    test_bad_discs();
    test_bad_iso();
    test_system_cnf();
    test_exe_header();
    return check_result();
}
