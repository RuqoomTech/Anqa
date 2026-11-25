// The PS1 memory bus (#83): every region at each of its addresses, access widths and byte
// lanes, the read-only BIOS, and unmapped accesses logged up to the limit. The BIOS here is
// a pattern made in the test, never a dump.
#include "check.h"
#include "mem/bus.h"

#include <string>
#include <vector>

using namespace anqa::ps1;

namespace {

std::vector<std::string> lines;
void capture(void*, const char* message) { lines.emplace_back(message); }

uint32_t r32(Bus& b, uint32_t addr, bool* ok = nullptr) {
    uint32_t v = 0xDEADBEEF;
    const bool r = b.read32(addr, &v);
    if (ok) *ok = r;
    return v;
}

void check_ram_mirrors() {
    Bus b;
    CHECK(b.write32(0x00001000, 0x11223344));
    // Four images of the 2 MB in the first 8 MB, in each of KUSEG, KSEG0 and KSEG1.
    for (uint32_t seg : {0x00000000u, 0x80000000u, 0xA0000000u})
        for (uint32_t image = 0; image < 4; ++image) CHECK_EQ(r32(b, seg + image * kRamBytes + 0x1000), 0x11223344u);
    CHECK(b.write32(0xA07FFFFC, 0xCAFEF00D));  // the last word of the last image
    CHECK_EQ(r32(b, 0x001FFFFC), 0xCAFEF00Du);
    bool ok = true;
    CHECK_EQ(r32(b, 0x00800000, &ok), 0u);  // past the 8 MB window: nothing
    CHECK(!ok);
    CHECK_EQ(b.unmapped(), 1u);
}

void check_widths() {
    Bus b;
    CHECK(b.write32(0x80000100, 0x44332211));
    uint8_t v8 = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(b.read8(0x80000100 + i, &v8));
        CHECK_EQ(v8, 0x11 * (i + 1));
    }
    uint16_t v16 = 0;
    CHECK(b.read16(0x80000102, &v16));
    CHECK_EQ(v16, 0x4433);
    CHECK(b.write8(0x80000101, 0xAA));
    CHECK(b.write16(0x80000102, 0xBBCC));
    CHECK_EQ(r32(b, 0x80000100), 0xBBCCAA11u);
}

void check_scratchpad() {
    lines.clear();
    Bus b(capture, nullptr);
    CHECK(b.write32(0x1F800000, 0x01020304));
    CHECK_EQ(r32(b, 0x9F800000), 0x01020304u);
    CHECK(b.write16(0x9F8003FE, 0x5566));
    uint16_t v = 0;
    CHECK(b.read16(0x1F8003FE, &v));
    CHECK_EQ(v, 0x5566);
    bool ok = true;
    CHECK_EQ(r32(b, 0xBF800000, &ok), 0u);  // psx-spx: not mirrored in KSEG1
    CHECK(!ok);
    CHECK(!b.write32(0xBF800000, 1));
    CHECK_EQ(r32(b, 0x1F800000), 0x01020304u);
    uint8_t past = 0xFF;
    CHECK(!b.read8(0x1F800400, &past));  // just past the 1 KB
    CHECK_EQ(past, 0);
    CHECK_EQ(b.unmapped(), 3u);
    CHECK_EQ(lines.size(), 3u);
    CHECK_EQ(lines.empty() ? "" : lines[0], std::string("bus: read32 at 0xbf800000: no memory there"));
}

void check_bios() {
    lines.clear();
    Bus b(capture, nullptr);
    std::string err;
    CHECK(!b.load_bios(std::vector<uint8_t>(kBiosBytes - 1), &err));
    CHECK_EQ(err, std::string("BIOS is 524287 bytes, not 524288"));
    CHECK(!b.load_bios(std::vector<uint8_t>(kBiosBytes * 2), &err));
    CHECK_EQ(err, std::string("BIOS is 1048576 bytes, not 524288"));

    std::vector<uint8_t> image(kBiosBytes);
    for (size_t i = 0; i < image.size(); ++i) image[i] = static_cast<uint8_t>(i * 7 + (i >> 8));
    CHECK(b.load_bios(image, &err));
    const uint32_t want = image[0x100] | image[0x101] << 8 | image[0x102] << 16 | static_cast<uint32_t>(image[0x103]) << 24;
    for (uint32_t seg : {0x00000000u, 0x80000000u, 0xA0000000u}) CHECK_EQ(r32(b, seg + 0x1FC00100), want);
    uint8_t last = 0;
    CHECK(b.read8(0xBFC7FFFF, &last));
    CHECK_EQ(last, image[kBiosBytes - 1]);

    // Read-only: the write is ignored and logged, and isn't a bus error.
    CHECK(b.write32(0xBFC00100, 0));
    CHECK_EQ(r32(b, 0xBFC00100), want);
    CHECK_EQ(lines.size(), 1u);
    CHECK_EQ(lines.empty() ? "" : lines[0], std::string("bus: write32 at 0xbfc00100: BIOS ROM is read-only, ignored"));
    // The 512 KB aren't mirrored above themselves (psx-spx: disabled by default).
    bool ok = true;
    r32(b, 0xBFC80000, &ok);
    CHECK(!ok);
}

void check_io_and_cache_control() {
    Bus b;
    CHECK(b.write32(0x1F801060, 0x00000B88));  // RAM size, as the BIOS writes it
    CHECK_EQ(r32(b, 0xBF801060), 0xB88u);
    CHECK(b.write16(0x9F801FFE, 0x1234));  // the last I/O halfword
    uint16_t v = 0;
    CHECK(b.read16(0xBF801FFE, &v));
    CHECK_EQ(v, 0x1234);
    CHECK(b.write32(0xFFFE0130, 0x0001E988));
    CHECK_EQ(r32(b, 0xFFFE0130), 0x1E988u);
    bool ok = true;
    for (uint32_t addr : {0xFFFE0000u, 0xFFFE0134u, 0xC0000000u, 0x20000000u, 0x7FFFFFFCu, 0x1FA00000u, 0x1F804000u}) {
        r32(b, addr, &ok);
        CHECK(!ok);
    }
}

void check_expansions() {
    lines.clear();
    Bus b(capture, nullptr);
    bool ok = false;
    CHECK_EQ(r32(b, 0x1F000084, &ok), 0u);  // the BIOS's pre-boot ID check
    CHECK(ok);
    CHECK_EQ(r32(b, 0xBF000000, &ok), 0u);
    CHECK(ok);
    CHECK(b.write8(0x1F802041, 0x0F));  // a POST code
    uint8_t post = 0xFF;
    CHECK(b.read8(0xBF802041, &post));
    CHECK_EQ(post, 0);
    CHECK_EQ(b.unmapped(), 0u);
    CHECK_EQ(lines.size(), 2u);  // once per region
    CHECK_EQ(lines.size() == 2 ? lines[1] : "", std::string("bus: expansion 2 at 0x1f802041: nothing connected"));
}

// Misaligned accesses are refused, even at the last bytes of each region.
void check_misaligned() {
    lines.clear();
    Bus b(capture, nullptr);
    CHECK(b.write32(0x801FFFFC, 0x11223344));
    for (uint32_t addr : {0x801FFFFEu, 0x1F8003FEu, 0x1F801FFEu, 0xBFC7FFFEu, 0x80000001u}) {
        bool ok = true;
        CHECK_EQ(r32(b, addr, &ok), 0u);
        CHECK(!ok);
        CHECK(!b.write32(addr, 0xFFFFFFFF));
    }
    uint16_t v16 = 1;
    CHECK(!b.read16(0x801FFFFF, &v16));
    CHECK_EQ(v16, 0);
    CHECK(!b.write16(0x80000003, 0));
    CHECK_EQ(r32(b, 0x801FFFFC), 0x11223344u);  // nothing was written
    CHECK_EQ(b.unmapped(), 0u);                 // refused, not unmapped
    CHECK_EQ(lines.empty() ? "" : lines[0], std::string("bus: read32 at 0x801ffffe: misaligned, refused"));
}

void check_log_limit() {
    lines.clear();
    Bus b(capture, nullptr);
    for (uint32_t i = 0; i < 100; ++i) CHECK(!b.write32(0x1F900000 + 4 * i, i));
    CHECK_EQ(b.unmapped(), 100u);
    CHECK_EQ(lines.size(), Bus::kLogLimit + 1);
    CHECK_EQ(lines.empty() ? "" : lines.back(), std::string("bus: more than 16 accesses logged; counting the rest only"));
    Bus quiet;  // no log callback
    uint32_t v = 0;
    CHECK(!quiet.read32(0x1F900000, &v));
    CHECK_EQ(quiet.unmapped(), 1u);
}

}  // namespace

int main() {
    check_ram_mirrors();
    check_widths();
    check_scratchpad();
    check_bios();
    check_io_and_cache_control();
    check_expansions();
    check_misaligned();
    check_log_limit();
    return check_result();
}
