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
#include "synth_disc.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace anqa::ps1;
using namespace anqa::ps1::synth;
using namespace std::literals;

namespace {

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

// find_boot_exe (#87): SYSTEM.CNF's BOOT file, its header and bytes; runs_exe against RAM.
void test_find_boot_exe() {
    const char* cue = "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
    Bytes exe = make_exe(0x80010010, 0x80010000, 0x800);
    for (uint32_t i = 0; i < 0x800; i++) exe[kExeHeaderBytes + i] = static_cast<uint8_t>(i * 13 + 1);
    Files files;
    IsoBuilder iso;
    iso.build("BOOT = cdrom:\\BOOT.EXE;1\r\n", exe);
    files.bytes["data.bin"] = iso.raw_track();
    auto disc = open_disc(files, cue);
    std::string err;
    const auto b = disc ? find_boot_exe(*disc, &err) : std::nullopt;
    CHECK(b && b->cnf_found && b->cnf.boot == "BOOT.EXE;1" && b->entry.lba == 25 && b->file == exe);
    if (!b) return;
    CHECK_EQ(b->header.pc, 0x80010010u);

    // RAM with the EXE's code at its load address: running it, in KSEG0 or KUSEG.
    std::vector<uint32_t> ram(0x200000 / 4);
    std::memcpy(&ram[0x10000 / 4], &exe[kExeHeaderBytes], 0x800);
    const auto word = [&](uint32_t addr) { return ram[(addr & 0x1FFFFF) / 4]; };
    CHECK(runs_exe(*b, 0x80010100, word));
    CHECK(runs_exe(*b, 0x00010000, word));
    CHECK(!runs_exe(*b, 0x80010800, word));  // past its code
    CHECK(!runs_exe(*b, 0x8000FFFC, word));  // before it
    ram[(0x10010 + 252) / 4] ^= 1;           // the last word compared from the entry point
    CHECK(!runs_exe(*b, 0x80010100, word));  // the BIOS shell there, not the EXE

    // Without SYSTEM.CNF it boots PSX.EXE;1, which this disc doesn't have.
    Files f2;
    IsoBuilder iso2;
    iso2.build("", exe);
    f2.bytes["data.bin"] = iso2.raw_track();
    auto d2 = open_disc(f2, cue);
    CHECK(d2 && !find_boot_exe(*d2, &err));
    CHECK_EQ(err.rfind("boot file: ", 0), 0u);
    CHECK(err.find("PSX.EXE") != std::string::npos);

    // A boot file that isn't an EXE.
    Files f3;
    IsoBuilder iso3;
    iso3.build("BOOT = cdrom:\\BOOT.EXE;1\r\n", Bytes(0x900, 7));
    f3.bytes["data.bin"] = iso3.raw_track();
    auto d3 = open_disc(f3, cue);
    CHECK(d3 && !find_boot_exe(*d3, &err));
    CHECK_EQ(err, std::string("BOOT.EXE;1: not a PS-X EXE (no magic)"));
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
    test_find_boot_exe();
    return check_result();
}
