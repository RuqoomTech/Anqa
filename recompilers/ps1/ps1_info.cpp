// ps1_info <dump.cue> [--disasm N]: prints a PS1 dump's tracks, SYSTEM.CNF and boot EXE header
// (#81), and with --disasm the first N instructions from its pc (#82).
// Reads the files only. Without --disasm it prints no disc contents beyond those fields; the
// --disasm listing is the game's own code, so keep it local: never commit or post it.
#include "disc/boot.h"
#include "disc/disc.h"
#include "exe_listing.h"
#include "tools/open_cue.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace anqa::ps1;

namespace {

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
    unsigned long disasm_count = 0;
    if (argc == 4 && std::strcmp(argv[2], "--disasm") == 0 && argv[3][0] != '-') {
        char* end = nullptr;
        disasm_count = std::strtoul(argv[3], &end, 10);
        if (*end || disasm_count > UINT32_MAX) disasm_count = 0;
    }
    if (argc != 2 && disasm_count == 0) {
        std::fprintf(stderr, "usage: ps1_info <dump.cue> [--disasm N]\n");
        return 2;
    }
    std::string err;
    const auto disc = open_cue(argv[1], &err);
    if (!disc) return fail(err);

    std::printf("%zu tracks, %u sectors (%s)\n", disc->tracks().size(), disc->sectors(), msf_text(disc->sectors()).c_str());
    std::printf("  track  type        pregap    start     end       sectors\n");
    for (const Track& t : disc->tracks()) {
        std::printf("  %5d  %-10s  %s  %s  %s  %u\n", t.number, track_type_name(t.type), msf_text(t.pregap_start).c_str(),
                    msf_text(t.start).c_str(), msf_text(t.end).c_str(), t.end - t.start);
    }

    const auto boot = find_boot_exe(*disc, &err);
    if (!boot) return fail(err);
    const SystemCnf& cnf = boot->cnf;
    if (boot->cnf_found) {
        std::printf("SYSTEM.CNF: BOOT %s, TCB 0x%x, EVENT 0x%x, STACK 0x%08x\n", cnf.boot.c_str(), cnf.tcb, cnf.event, cnf.stack);
    } else {
        std::printf("no SYSTEM.CNF (%s): booting %s\n", boot->cnf_missing.c_str(), cnf.boot.c_str());
    }
    const std::vector<uint8_t>& exe = boot->file;
    const ExeHeader* h = &boot->header;
    std::printf("EXE %s: %zu bytes at LBA %u\n", cnf.boot.c_str(), exe.size(), boot->entry.lba);
    std::printf("  pc 0x%08x  gp 0x%08x  load 0x%08x size 0x%x\n", h->pc, h->gp, h->t_addr, h->t_size);
    std::printf("  data 0x%08x size 0x%x  bss 0x%08x size 0x%x  stack 0x%08x + 0x%x\n", h->d_addr, h->d_size,
                h->b_addr, h->b_size, h->s_addr, h->s_size);
    if (!disasm_count) return 0;
    const auto listing = list_exe(exe, *h, static_cast<uint32_t>(disasm_count), &err);
    if (!listing) return fail(cnf.boot + ": " + err);
    std::fputs(listing->c_str(), stdout);
    return 0;
}
