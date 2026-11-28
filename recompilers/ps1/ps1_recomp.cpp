// ps1_recomp <program.exe | dump.cue> -o <out.c> [--entry <hex address>]... (#91): recompiles
// a PS-X EXE, or the EXE a disc boots, into a module's C source (emit_c.h). Build it as a
// shared library against runtimes/ps1/recomp and pass it to the runtime as its module.
// Reads the files only. The output is the game's code, translated: keep it local unless the
// owner decides otherwise (ADR 0018).
#include "analysis.h"
#include "disc/boot.h"
#include "emit_c.h"
#include "tools/open_cue.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <strings.h>

using namespace anqa::ps1;

namespace {

int fail(const std::string& what) {
    std::fprintf(stderr, "ps1_recomp: %s\n", what.c_str());
    return 1;
}

bool ends_with(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() >= n && strcasecmp(s.c_str() + s.size() - n, tail) == 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::string in, out;
    std::vector<uint32_t> entries;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "-o" && i + 1 < argc) {
            out = argv[++i];
        } else if (a == "--entry" && i + 1 < argc) {
            char* end = nullptr;
            const unsigned long v = std::strtoul(argv[++i], &end, 16);
            if (*end || v > UINT32_MAX) return fail(std::string("not an address: ") + argv[i]);
            entries.push_back(static_cast<uint32_t>(v));
        } else if (in.empty() && a[0] != '-') {
            in = a;
        } else {
            in.clear();
            break;
        }
    }
    if (in.empty() || out.empty()) {
        std::fprintf(stderr, "usage: ps1_recomp <program.exe | dump.cue> -o <out.c> [--entry <hex address>]...\n");
        return 2;
    }

    std::string err;
    std::vector<uint8_t> file;
    if (ends_with(in, ".cue")) {
        const auto disc = open_cue(in, &err);
        if (!disc) return fail(err);
        auto boot = find_boot_exe(*disc, &err);
        if (!boot) return fail(err);
        file = std::move(boot->file);
    } else {
        std::ifstream f(in, std::ios::binary);
        if (!f) return fail("can't open " + in);
        file.assign(std::istreambuf_iterator<char>(f), {});
    }
    recomp::Image image;
    uint32_t entry = 0;
    if (!recomp::load_exe(file, &image, &entry, &err)) return fail(in + ": " + err);

    const recomp::Program p = recomp::analyze(std::move(image), entry, entries);
    size_t blocks = 0, insns = 0, tables = 0;
    for (const recomp::Function& f : p.functions) {
        blocks += f.blocks.size();
        tables += f.table_targets.size();
        for (const recomp::Block& b : f.blocks) insns += b.count;
    }
    std::ofstream o(out, std::ios::binary);
    o << recomp::emit_c(p);
    o.close();
    if (!o) return fail("can't write " + out);
    std::printf("ps1_recomp: %zu functions, %zu blocks, %zu instructions, %zu jump table targets\n",
                p.functions.size(), blocks, insns, tables);
    return 0;
}
