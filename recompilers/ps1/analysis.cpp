#include "analysis.h"

#include "disc/boot.h"

#include <algorithm>
#include <deque>

namespace anqa::ps1::recomp {
namespace {

constexpr uint32_t kTableScan = 256;  // jump table entries read when no bound check is found

// The value `reg` holds at `pc` if the code just before it builds a constant there (lui, then
// addiu or ori); false if it doesn't.
bool constant_at(const Image& img, uint32_t pc, uint32_t reg, uint32_t* value, int depth = 0) {
    for (uint32_t i = 1; i <= 12 && depth < 4; ++i) {
        const uint32_t at = pc - 4 * i;
        if (!img.contains(at)) return false;
        const Insn in = decode(img.word(at));
        if (set_reg(in) != reg && load_reg(in) != reg) continue;
        uint32_t base = 0;
        switch (in.op) {
            case Op::Lui: *value = in.imm() << 16; return true;
            case Op::Addiu:
                if (in.rs() != reg || !constant_at(img, at, reg, &base, depth + 1)) return false;
                *value = base + static_cast<uint32_t>(in.simm());
                return true;
            case Op::Ori:
                if (in.rs() != reg || !constant_at(img, at, reg, &base, depth + 1)) return false;
                *value = base | in.imm();
                return true;
            default: return false;
        }
    }
    return false;
}

// Explores the code reachable from function starts, collecting block starts.
struct Walker {
    Walker(const Image& i, const std::set<uint32_t>* f) : img(i), functions(f) {}

    const Image& img;
    const std::set<uint32_t>* functions;  // others' starts end a jump there (a tail call); null: none
    uint32_t self = 0;
    std::set<uint32_t> starts, walked, calls, tables;
    std::deque<uint32_t> work;

    void start(uint32_t addr) {
        if (img.contains(addr) && starts.insert(addr).second) work.push_back(addr);
    }

    void explore(uint32_t entry) {
        self = entry;
        start(entry);
        while (!work.empty()) {
            const uint32_t s = work.front();
            work.pop_front();
            if (walked.count(s)) continue;  // already explored: only a new block boundary
            walk(s);
        }
    }

    void walk(uint32_t addr) {
        for (;; addr += 4) {
            if (!img.contains(addr)) return;  // the edge leaves the image
            if (walked.count(addr)) {
                start(addr);  // joins code already explored
                return;
            }
            walked.insert(addr);
            const Insn in = decode(img.word(addr));
            const Flow f = flow(in);
            if (f == Flow::Next) continue;
            if (f == Flow::Stop) return;
            if (f == Flow::Leave || f == Flow::Trap) {
                start(addr + 4);
                return;
            }
            if (img.contains(addr + 4)) walked.insert(addr + 4);  // the delay slot
            successors(in, addr);
            return;
        }
    }

    void successors(const Insn& in, uint32_t pc) {
        const uint32_t after = pc + 8;
        switch (flow(in)) {
            case Flow::Branch: {
                const int taken = branch_taken(in);
                if (taken != 0) start(in.branch_target(pc));
                if (taken != 1) start(after);
                break;
            }
            case Flow::Jump: {
                const uint32_t t = in.jump_target(pc);
                if (!functions || t == self || !functions->count(t)) start(t);
                break;
            }
            case Flow::Call:
                calls.insert(in.jump_target(pc));
                start(after);
                break;
            case Flow::CallCond:
                if (branch_taken(in) != 0) calls.insert(in.branch_target(pc));
                start(after);
                break;
            case Flow::JumpReg:
                if (in.rs() == 31) break;  // a return
                for (const uint32_t t : jump_table(img, pc)) {
                    tables.insert(t);
                    start(t);
                }
                break;
            case Flow::CallReg: start(after); break;
            default: break;
        }
    }
};

// Blocks from the starts: each runs to its terminator or to the next start.
std::vector<Block> cut(const Image& img, const std::set<uint32_t>& starts) {
    std::vector<Block> blocks;
    for (const uint32_t s : starts) {
        Block b{s, 0};
        for (uint32_t addr = s; img.contains(addr); addr += 4) {
            if (b.count && starts.count(addr)) break;
            ++b.count;
            const Flow f = flow(decode(img.word(addr)));
            if (f == Flow::Next) continue;
            if (f != Flow::Stop && f != Flow::Leave && f != Flow::Trap && img.contains(addr + 4)) ++b.count;
            break;
        }
        blocks.push_back(b);
    }
    return blocks;
}

}  // namespace

int branch_taken(const Insn& in) {
    const bool zero = in.rs() == 0;
    switch (in.op) {
        case Op::Beq: return in.rs() == in.rt() ? 1 : -1;
        case Op::Bne: return in.rs() == in.rt() ? 0 : -1;
        case Op::Bgez: case Op::Blez: case Op::Bgezal: return zero ? 1 : -1;
        case Op::Bltz: case Op::Bgtz: case Op::Bltzal: return zero ? 0 : -1;
        case Op::Bc2f: return 1;  // the interpreter's: the GTE never sets its flag line
        case Op::Bc2t: return 0;
        default: return -1;
    }
}

uint32_t Image::word(uint32_t addr) const {
    if (!contains(addr)) return 0;
    const uint8_t* p = bytes.data() + (addr - base);
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}

Flow flow(const Insn& in) {
    switch (in.op) {
        case Op::Bltz: case Op::Bgez: case Op::Beq: case Op::Bne: case Op::Blez: case Op::Bgtz:
        case Op::Bc2f: case Op::Bc2t: return Flow::Branch;
        case Op::J: return Flow::Jump;
        case Op::Jal: return Flow::Call;
        case Op::Bltzal: case Op::Bgezal: return Flow::CallCond;
        case Op::Jr: return Flow::JumpReg;
        case Op::Jalr: return Flow::CallReg;
        case Op::Syscall: case Op::Break: return Flow::Trap;
        case Op::Mfc0: case Op::Mtc0: case Op::Rfe: return Flow::Leave;
        case Op::Invalid: case Op::Count: case Op::Cop1: case Op::Cop3: case Op::Lwc0: case Op::Lwc1:
        case Op::Lwc3: case Op::Swc0: case Op::Swc1: case Op::Swc3: return Flow::Stop;
        default: return Flow::Next;
    }
}

uint32_t set_reg(const Insn& in) {
    switch (in.op) {
        case Op::Sll: case Op::Srl: case Op::Sra: case Op::Sllv: case Op::Srlv: case Op::Srav:
        case Op::Mfhi: case Op::Mflo: case Op::Add: case Op::Addu: case Op::Sub: case Op::Subu:
        case Op::And: case Op::Or: case Op::Xor: case Op::Nor: case Op::Slt: case Op::Sltu:
        case Op::Jalr: return in.rd();
        case Op::Addi: case Op::Addiu: case Op::Slti: case Op::Sltiu: case Op::Andi: case Op::Ori:
        case Op::Xori: case Op::Lui: return in.rt();
        case Op::Jal: case Op::Bltzal: case Op::Bgezal: return 31;
        default: return 0;
    }
}

uint32_t load_reg(const Insn& in) {
    switch (in.op) {
        case Op::Lb: case Op::Lh: case Op::Lwl: case Op::Lw: case Op::Lbu: case Op::Lhu: case Op::Lwr:
        case Op::Mfc0: case Op::Mfc2: case Op::Cfc2: return in.rt();
        default: return 0;
    }
}

bool touches(const Insn& in, uint32_t reg) {
    if (reg == 0) return false;
    return in.rs() == reg || in.rt() == reg || in.rd() == reg || set_reg(in) == reg;
}

bool load_exe(std::span<const uint8_t> file, Image* image, uint32_t* entry, std::string* err) {
    const auto h = parse_exe(file, err);
    if (!h) return false;
    image->base = h->t_addr;
    image->bytes.assign(file.begin() + kExeHeaderBytes, file.begin() + kExeHeaderBytes + h->t_size);
    *entry = h->pc;
    return true;
}

std::vector<uint32_t> jump_table(const Image& img, uint32_t pc) {
    const uint32_t reg = decode(img.word(pc)).rs();
    // The load of the target: lw reg, off(base), a few instructions back.
    uint32_t load = 0, base = 0;
    int32_t off = 0;
    for (uint32_t i = 1; i <= 8 && !load; ++i) {
        const uint32_t at = pc - 4 * i;
        if (!img.contains(at)) return {};
        const Insn in = decode(img.word(at));
        if (in.op == Op::Lw && in.rt() == reg) {
            load = at, base = in.rs(), off = in.simm();
        } else if (set_reg(in) == reg || load_reg(in) == reg || flow(in) != Flow::Next) {
            return {};
        }
    }
    if (!load) return {};
    // base = table + index: addu base, x, y with x or y a constant.
    uint32_t table = 0;
    bool found = false;
    for (uint32_t i = 1; i <= 8 && !found; ++i) {
        const uint32_t at = load - 4 * i;
        if (!img.contains(at)) return {};
        const Insn in = decode(img.word(at));
        if (set_reg(in) != base && load_reg(in) != base) continue;
        if (in.op != Op::Addu) return {};
        uint32_t v = 0;
        if (constant_at(img, at, in.rs(), &v) || constant_at(img, at, in.rt(), &v)) {
            table = v + static_cast<uint32_t>(off);
            found = true;
        } else {
            return {};
        }
    }
    if (!found) return {};
    // The bound: sltiu x, index, N before the table's address is taken.
    uint32_t count = 0;
    for (uint32_t i = 1; i <= 32 && !count; ++i) {
        const uint32_t at = load - 4 * i;
        if (!img.contains(at)) break;
        const Insn in = decode(img.word(at));
        if (in.op == Op::Sltiu) count = static_cast<uint32_t>(in.simm());
    }
    std::vector<uint32_t> targets;
    for (uint32_t k = 0; k < (count ? std::min(count, 4096u) : kTableScan); ++k) {
        const uint32_t at = table + 4 * k;
        if (!img.contains(at)) break;
        const uint32_t t = img.word(at);
        if (!img.contains(t)) {
            if (count) continue;
            break;  // no bound: the table ends at the first word that isn't a code address
        }
        targets.push_back(t);
    }
    return targets;
}

Program analyze(Image image, uint32_t entry, const std::vector<uint32_t>& entries) {
    Program p;
    p.image = std::move(image);
    p.entry = entry;
    const Image& img = p.image;
    std::set<uint32_t> starts;
    std::deque<uint32_t> work;
    const auto add = [&](uint32_t f) {
        if (img.contains(f) && starts.insert(f).second) work.push_back(f);
    };
    add(entry);
    for (const uint32_t e : entries) add(e);
    // Every function first, so a jump to one is known as a tail call when cutting the others.
    while (!work.empty()) {
        Walker w{img, nullptr};
        w.explore(work.front());
        work.pop_front();
        for (const uint32_t t : w.calls) add(t);
    }
    for (const uint32_t s : starts) {
        Walker w{img, &starts};
        w.explore(s);
        Function f;
        f.start = s;
        f.blocks = cut(img, w.starts);
        f.table_targets = std::move(w.tables);
        f.lo = UINT32_MAX;
        for (const Block& b : f.blocks) {
            f.lo = std::min(f.lo, b.start);
            f.hi = std::max(f.hi, b.start + 4 * b.count);
        }
        p.function_at[s] = static_cast<uint32_t>(p.functions.size());
        p.functions.push_back(std::move(f));
    }
    return p;
}

}  // namespace anqa::ps1::recomp
