// A dump's CUE sheet and its BIN files from the host's file system, for the Linux tools
// (ps1_info, ps1_shot). The runtime reads them through phal instead.
#pragma once

#include "disc/cue.h"
#include "disc/disc.h"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace anqa::ps1 {

class FileSource : public Source {
public:
    FileSource(int fd, uint64_t size) : fd_(fd), size_(size) {}
    ~FileSource() override { close(fd_); }
    uint64_t size() const override { return size_; }
    bool read(uint64_t offset, void* buf, size_t size) override {
        auto* p = static_cast<uint8_t*>(buf);
        while (size) {
            const ssize_t n = pread(fd_, p, size, static_cast<off_t>(offset));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            p += n, offset += static_cast<uint64_t>(n), size -= static_cast<size_t>(n);
        }
        return true;
    }

private:
    int fd_;
    uint64_t size_;
};

// The disc of the CUE sheet at `cue_path`, its BINs beside it; nullptr with *err set.
inline std::unique_ptr<Disc> open_cue(const std::filesystem::path& cue_path, std::string* err) {
    std::ifstream in(cue_path, std::ios::binary);
    if (!in) {
        *err = cue_path.string() + ": can't open";
        return nullptr;
    }
    // At most one byte over parse_cue's 64 KiB limit, so a BIN passed by mistake isn't read whole.
    std::string text(64 * 1024 + 1, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(in.gcount()));
    const auto cue = parse_cue(text, err);
    if (!cue) {
        *err = cue_path.filename().string() + ": " + *err;
        return nullptr;
    }
    const std::filesystem::path dir = cue_path.parent_path();
    const Opener open = [&](const std::string& name, std::string* e) -> std::unique_ptr<Source> {
        const std::filesystem::path p = dir / name;
        // O_NONBLOCK: a FIFO would block open() before the regular-file check below.
        const int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        struct stat st {};
        if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
            *e = name + ": " + (fd < 0 ? std::strerror(errno) : "not a regular file");
            if (fd >= 0) close(fd);
            return nullptr;
        }
        return std::make_unique<FileSource>(fd, static_cast<uint64_t>(st.st_size));
    };
    return Disc::open(*cue, open, err);
}

}  // namespace anqa::ps1
