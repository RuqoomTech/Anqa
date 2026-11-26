#include "disc/boot.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace anqa::ps1 {
namespace {

constexpr uint32_t kRamBytes = 0x200000;

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (std::toupper(static_cast<unsigned char>(a[i])) != std::toupper(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::optional<uint32_t> parse_hex(std::string_view s) {
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.remove_prefix(2);
    if (s.empty() || s.size() > 8) return std::nullopt;
    uint32_t v = 0;
    for (char c : s) {
        const int d = std::isdigit(static_cast<unsigned char>(c)) ? c - '0'
                    : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) return std::nullopt;
        v = v << 4 | static_cast<uint32_t>(d);
    }
    return v;
}

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

}  // namespace

std::optional<SystemCnf> parse_system_cnf(std::string_view text, std::string* err) {
    // Zero padding or a DOS end-of-file byte (0x1A, on real discs) ends the text.
    text = text.substr(0, text.find_first_of(std::string_view("\0\x1A", 2)));
    SystemCnf cnf;
    size_t line_no = 0;
    while (!text.empty()) {
        line_no++;
        const size_t nl = text.find('\n');
        const std::string_view line = trim(text.substr(0, nl));
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        if (line.empty()) continue;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;  // not KEY = value: ignored, as the BIOS does
        const std::string_view key = trim(line.substr(0, eq));
        std::string_view value = trim(line.substr(eq + 1));
        value = value.substr(0, value.find_first_of(" \t"));  // a path never has spaces
        auto bad = [&](const char* why) -> std::optional<SystemCnf> {
            *err = "SYSTEM.CNF line " + std::to_string(line_no) + ": " + std::string(key) + " " + why;
            return std::nullopt;
        };
        if (iequals(key, "BOOT")) {
            if (value.size() < 6 || !iequals(value.substr(0, 6), "cdrom:")) return bad("doesn't start with cdrom:");
            value.remove_prefix(6);
            while (!value.empty() && value.front() == '\\') value.remove_prefix(1);
            if (value.empty()) return bad("has no file name");
            cnf.boot = std::string(value);
        } else if (iequals(key, "TCB") || iequals(key, "EVENT") || iequals(key, "STACK")) {
            const auto v = parse_hex(value);
            if (!v) return bad("isn't a hex number");
            (iequals(key, "TCB") ? cnf.tcb : iequals(key, "EVENT") ? cnf.event : cnf.stack) = *v;
        }  // other keys: ignored, as the BIOS does
    }
    return cnf;
}

std::optional<ExeHeader> parse_exe(std::span<const uint8_t> file, std::string* err) {
    if (file.size() < kExeHeaderBytes) {
        *err = "EXE of " + std::to_string(file.size()) + " bytes, shorter than its 2048-byte header";
        return std::nullopt;
    }
    if (std::memcmp(file.data(), "PS-X EXE", 8) != 0) {
        *err = "not a PS-X EXE (no magic)";
        return std::nullopt;
    }
    const uint8_t* p = file.data();
    ExeHeader h{le32(p + 0x10), le32(p + 0x14), le32(p + 0x18), le32(p + 0x1C), le32(p + 0x20),
                le32(p + 0x24), le32(p + 0x28), le32(p + 0x2C), le32(p + 0x30), le32(p + 0x34)};
    const uint32_t region = h.t_addr >> 29;  // KUSEG 0, KSEG0 4, KSEG1 5
    const uint32_t phys = h.t_addr & 0x1FFFFFFF;
    if (h.t_size == 0 || h.t_size > file.size() - kExeHeaderBytes) {
        *err = "EXE code size " + std::to_string(h.t_size) + " doesn't fit the file (" + std::to_string(file.size()) + " bytes)";
        return std::nullopt;
    }
    if ((region != 0 && region != 4 && region != 5) || phys >= kRamBytes || h.t_size > kRamBytes - phys) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "EXE loads 0x%x bytes at 0x%08x, outside the 2 MB of RAM", h.t_size, h.t_addr);
        *err = buf;
        return std::nullopt;
    }
    if (h.pc & 3) {
        *err = "EXE entry point isn't word-aligned";
        return std::nullopt;
    }
    return h;
}

std::optional<BootExe> find_boot_exe(Disc& disc, std::string* err) {
    const auto iso = Iso9660::open(disc, err);
    if (!iso) return std::nullopt;
    BootExe b{};
    if (const auto entry = iso->find("SYSTEM.CNF", err)) {
        std::vector<uint8_t> bytes;
        if (!iso->read(*entry, 4096, &bytes, err)) {
            *err = "SYSTEM.CNF: " + *err;
            return std::nullopt;
        }
        const auto cnf = parse_system_cnf(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), err);
        if (!cnf) return std::nullopt;
        b.cnf = *cnf;
        b.cnf_found = true;
    } else {
        b.cnf_missing = *err;
    }
    const auto entry = iso->find(b.cnf.boot, err);
    if (!entry) {
        *err = "boot file: " + *err;
        return std::nullopt;
    }
    b.entry = *entry;
    if (!iso->read(*entry, kRamBytes + kExeHeaderBytes, &b.file, err)) {
        *err = "boot file: " + *err;
        return std::nullopt;
    }
    const auto h = parse_exe(b.file, err);
    if (!h) {
        *err = b.cnf.boot + ": " + *err;
        return std::nullopt;
    }
    b.header = *h;
    return b;
}

}  // namespace anqa::ps1
