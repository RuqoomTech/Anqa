#include "disc/iso9660.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace anqa::ps1 {
namespace {

constexpr uint32_t kFirstDescriptor = 16;
constexpr uint32_t kMaxDescriptors = 32;
constexpr uint32_t kMaxDirBytes = 1024 * 1024;
constexpr int kMaxDepth = 8;  // ISO9660's own limit

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

// In 64 bits: a size near 4 GiB must not wrap to a few sectors.
uint64_t sectors_for(uint64_t bytes) { return (bytes + kDataBytes - 1) / kDataBytes; }

// "file.bin;1" -> "FILE.BIN", "README." -> "README".
std::string normalized(std::string_view name) {
    name = name.substr(0, name.find(';'));
    while (!name.empty() && name.back() == '.') name.remove_suffix(1);
    std::string out(name);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

constexpr uint8_t kFlagDirectory = 0x02;
constexpr uint8_t kFlagMoreExtents = 0x80;  // the file goes on in the next record

// One directory record at rec[0..len). False if malformed.
bool parse_record(const uint8_t* rec, uint32_t len, IsoEntry* entry, std::string_view* name, uint8_t* flags) {
    if (len < 34) return false;
    const uint8_t name_len = rec[32];
    if (33u + name_len > len || name_len == 0) return false;
    *flags = rec[25];
    *entry = {le32(rec + 2), le32(rec + 10), (*flags & kFlagDirectory) != 0};
    *name = std::string_view(reinterpret_cast<const char*>(rec + 33), name_len);
    return true;
}

bool inside(const Disc& disc, const IsoEntry& e) {
    return e.lba < disc.sectors() && sectors_for(e.size) <= disc.sectors() - e.lba;
}

}  // namespace

std::optional<Iso9660> Iso9660::open(Disc& disc, std::string* err) {
    uint8_t buf[kDataBytes];
    for (uint32_t s = kFirstDescriptor; s < kFirstDescriptor + kMaxDescriptors; s++) {
        if (!disc.read_data(s, buf, err)) {
            *err = "ISO9660: " + *err;
            return std::nullopt;
        }
        if (std::memcmp(buf + 1, "CD001", 5) != 0) break;
        if (buf[0] == 255) break;  // set terminator
        if (buf[0] != 1) continue;  // not the primary volume descriptor
        const uint16_t block = buf[128] | buf[129] << 8;
        if (block != kDataBytes) {
            *err = "ISO9660: block size " + std::to_string(block) + ", expected 2048";
            return std::nullopt;
        }
        IsoEntry root;
        std::string_view name;
        uint8_t flags;
        if (!parse_record(buf + 156, buf[156], &root, &name, &flags) || !root.directory || !inside(disc, root)) {
            *err = "ISO9660: bad root directory record";
            return std::nullopt;
        }
        return Iso9660(disc, root);
    }
    *err = "ISO9660: no primary volume descriptor";
    return std::nullopt;
}

std::optional<IsoEntry> Iso9660::find(std::string_view path, std::string* err) const {
    int parts = 0;
    for (size_t i = 0; i < path.size(); i++) {
        const bool sep = path[i] == '/' || path[i] == '\\';
        parts += !sep && (i == 0 || path[i - 1] == '/' || path[i - 1] == '\\');
    }
    if (parts > kMaxDepth) {
        *err = "path deeper than 8 directories";
        return std::nullopt;
    }
    IsoEntry dir = root_;
    std::string walked;
    int depth = 0;
    while (true) {
        while (!path.empty() && (path.front() == '/' || path.front() == '\\')) path.remove_prefix(1);
        if (path.empty()) {
            if (depth == 0) {
                *err = "empty path";
                return std::nullopt;
            }
            return dir;
        }
        depth++;
        if (!dir.directory) {
            *err = walked + " is not a directory";
            return std::nullopt;
        }
        const size_t cut = path.find_first_of("/\\");
        const std::string_view part = path.substr(0, cut);
        path.remove_prefix(cut == std::string_view::npos ? path.size() : cut);
        walked += (walked.empty() ? "" : "/") + std::string(part);
        const std::string want = normalized(part);

        if (dir.size > kMaxDirBytes) {
            *err = "directory of " + walked + " larger than 1 MiB";
            return std::nullopt;
        }
        bool found = false;
        uint8_t buf[kDataBytes];
        for (uint32_t s = 0; s < sectors_for(dir.size) && !found; s++) {
            if (!disc_->read_data(dir.lba + s, buf, err)) return std::nullopt;
            const uint32_t used = std::min<uint32_t>(kDataBytes, dir.size - s * kDataBytes);
            for (uint32_t off = 0; off < used;) {
                const uint8_t len = buf[off];
                if (len == 0) break;  // the rest of this sector is padding
                IsoEntry entry;
                std::string_view name;
                uint8_t flags;
                if (off + len > used || !parse_record(buf + off, len, &entry, &name, &flags)) {
                    *err = "bad directory record in sector " + std::to_string(dir.lba + s);
                    return std::nullopt;
                }
                off += len;
                if (name.size() == 1 && (name[0] == 0 || name[0] == 1)) continue;  // "." and ".."
                if (normalized(name) != want) continue;
                if (!inside(*disc_, entry)) {
                    *err = walked + " points outside the disc";
                    return std::nullopt;
                }
                if (flags & kFlagMoreExtents) {
                    *err = walked + " is stored in several extents (not supported)";
                    return std::nullopt;
                }
                dir = entry;
                found = true;
                break;
            }
        }
        if (!found) {
            *err = walked + " not found";
            return std::nullopt;
        }
    }
}

bool Iso9660::read(const IsoEntry& file, size_t max_bytes, std::vector<uint8_t>* out, std::string* err) const {
    if (file.size > max_bytes) {
        *err = "file of " + std::to_string(file.size) + " bytes, more than " + std::to_string(max_bytes);
        return false;
    }
    if (!inside(*disc_, file)) {
        *err = "file at LBA " + std::to_string(file.lba) + " runs past the end of the disc";
        return false;
    }
    const auto count = static_cast<uint32_t>(sectors_for(file.size));  // fits: inside the disc
    out->assign(static_cast<size_t>(count) * kDataBytes, 0);
    for (uint32_t s = 0; s < count; s++) {
        if (!disc_->read_data(file.lba + s, out->data() + static_cast<size_t>(s) * kDataBytes, err)) return false;
    }
    out->resize(file.size);
    return true;
}

}  // namespace anqa::ps1
