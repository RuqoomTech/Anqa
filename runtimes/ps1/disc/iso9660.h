// The ISO9660 file system on a PS1 disc's data track (#81). Only what the BIOS and games
// use: the primary volume descriptor and directories. ISO sector numbers are disc LBAs.
#pragma once

#include "disc/disc.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace anqa::ps1 {

struct IsoEntry {
    uint32_t lba;
    uint32_t size;  // bytes
    bool directory;
};

class Iso9660 {
public:
    // Reads the primary volume descriptor (sector 16 on). The disc must outlive this.
    static std::optional<Iso9660> open(Disc& disc, std::string* err);

    // A path like "SYSTEM.CNF", "\\DATA\\FILE.BIN;1" or "data/file.bin": either slash, any
    // case, the ";1" version optional.
    std::optional<IsoEntry> find(std::string_view path, std::string* err) const;

    // A file's bytes, refused if larger than max_bytes.
    bool read(const IsoEntry& file, size_t max_bytes, std::vector<uint8_t>* out, std::string* err) const;

private:
    explicit Iso9660(Disc& disc, IsoEntry root) : disc_(&disc), root_(root) {}
    Disc* disc_;
    IsoEntry root_;
};

}  // namespace anqa::ps1
