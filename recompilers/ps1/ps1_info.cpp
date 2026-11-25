// ps1_info <dump.cue> [--disasm N]: prints a PS1 dump's tracks, SYSTEM.CNF and boot EXE header
// (#81), and with --disasm the first N instructions from its pc (#82).
// Reads the files only. Without --disasm it prints no disc contents beyond those fields; the
// --disasm listing is the game's own code, so keep it local: never commit or post it.
#include "cpu/disasm.h"
#include "cpu/mips.h"
#include "disc/boot.h"
#include "disc/cue.h"
#include "disc/disc.h"
#include "disc/iso9660.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace anqa::ps1;

namespace {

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

std::string msf_text(uint32_t lba) {
    const Msf m = lba_to_msf(lba);
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02u:%02u:%02u", m.m, m.s, m.f);
    return buf;
}

int fail(const std::string& what) {
    std::fprintf(stderr, "ps1_info: %s\n", what.c_str());
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    // --disasm N: also disassemble N instructions from the EXE's pc (#82), and count the
    // words of its code that don't decode.
    long disasm_count = 0;
    if (argc == 4 && std::strcmp(argv[2], "--disasm") == 0) {
        char* end = nullptr;
        disasm_count = std::strtol(argv[3], &end, 10);
        if (*end || disasm_count <= 0) argc = 0;
    }
    if (argc != 2 && disasm_count == 0) {
        std::fprintf(stderr, "usage: ps1_info <dump.cue> [--disasm N]\n");
        return 2;
    }
    const fs::path cue_path = argv[1];
    std::ifstream in(cue_path, std::ios::binary);
    if (!in) return fail(cue_path.string() + ": can't open");
    // At most one byte over parse_cue's 64 KiB limit, so a BIN passed by mistake isn't read whole.
    std::string text(64 * 1024 + 1, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(in.gcount()));

    std::string err;
    const auto cue = parse_cue(text, &err);
    if (!cue) return fail(cue_path.filename().string() + ": " + err);
    const fs::path dir = cue_path.parent_path();
    const Opener open = [&](const std::string& name, std::string* e) -> std::unique_ptr<Source> {
        const fs::path p = dir / name;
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
    auto disc = Disc::open(*cue, open, &err);
    if (!disc) return fail(err);

    std::printf("%zu tracks, %u sectors (%s)\n", disc->tracks().size(), disc->sectors(), msf_text(disc->sectors()).c_str());
    std::printf("  track  type        pregap    start     end       sectors\n");
    for (const Track& t : disc->tracks()) {
        std::printf("  %5d  %-10s  %s  %s  %s  %u\n", t.number, track_type_name(t.type), msf_text(t.pregap_start).c_str(),
                    msf_text(t.start).c_str(), msf_text(t.end).c_str(), t.end - t.start);
    }

    const auto iso = Iso9660::open(*disc, &err);
    if (!iso) return fail(err);
    SystemCnf cnf;
    if (const auto entry = iso->find("SYSTEM.CNF", &err)) {
        std::vector<uint8_t> bytes;
        if (!iso->read(*entry, 4096, &bytes, &err)) return fail("SYSTEM.CNF: " + err);
        const auto parsed = parse_system_cnf(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &err);
        if (!parsed) return fail(err);
        cnf = *parsed;
        std::printf("SYSTEM.CNF: BOOT %s, TCB 0x%x, EVENT 0x%x, STACK 0x%08x\n", cnf.boot.c_str(), cnf.tcb, cnf.event, cnf.stack);
    } else {
        std::printf("no SYSTEM.CNF (%s): booting %s\n", err.c_str(), cnf.boot.c_str());
    }

    const auto exe_entry = iso->find(cnf.boot, &err);
    if (!exe_entry) return fail("boot file: " + err);
    std::vector<uint8_t> exe;
    if (!iso->read(*exe_entry, 2 * 1024 * 1024 + kExeHeaderBytes, &exe, &err)) return fail("boot file: " + err);
    const auto h = parse_exe(exe, &err);
    if (!h) return fail(cnf.boot + ": " + err);
    std::printf("EXE %s: %zu bytes at LBA %u\n", cnf.boot.c_str(), exe.size(), exe_entry->lba);
    std::printf("  pc 0x%08x  gp 0x%08x  load 0x%08x size 0x%x\n", h->pc, h->gp, h->t_addr, h->t_size);
    std::printf("  data 0x%08x size 0x%x  bss 0x%08x size 0x%x  stack 0x%08x + 0x%x\n", h->d_addr, h->d_size,
                h->b_addr, h->b_size, h->s_addr, h->s_size);
    if (!disasm_count) return 0;

    // parse_exe checked that t_size bytes follow the header.
    const auto word = [&](uint32_t n) {
        const uint8_t* p = exe.data() + kExeHeaderBytes + 4 * n;
        return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
    };
    const uint32_t words = h->t_size / 4;
    uint32_t invalid = 0;
    for (uint32_t n = 0; n < words; ++n) invalid += decode(word(n)).op == Op::Invalid;
    std::printf("code: %u words, %u don't decode (data, or instructions the decoder lacks)\n", words, invalid);
    if (h->pc < h->t_addr || (h->pc - h->t_addr) % 4) return fail("pc isn't a word in the loaded code");
    const uint32_t first = (h->pc - h->t_addr) / 4;
    for (uint32_t n = first; n < words && n - first < static_cast<unsigned long>(disasm_count); ++n) {
        const uint32_t pc = h->t_addr + 4 * n;
        std::printf("  %08x  %08x  %s\n", pc, word(n), disasm(word(n), pc).c_str());
    }
    return 0;
}
