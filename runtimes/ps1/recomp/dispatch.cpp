#include "recomp/dispatch.h"

#include "gte/gte.h"

#include <cstdio>

namespace anqa::ps1 {
namespace {

constexpr uint64_t kNever = UINT64_MAX;
constexpr uint32_t kRamPhys = 0x800000;     // the RAM window: 2 MB seen four times
constexpr uint32_t kKernelArea = 0x10000;   // the BIOS's own RAM: interpreted, never logged

bool segment_ok(uint32_t addr) {
    const uint32_t seg = addr >> 29;
    return seg == 0 || seg == 4 || seg == 5;  // KUSEG's RAM, KSEG0, KSEG1
}

bool interrupt_pending(const CpuState& s) {
    const uint32_t sr = s.cop0[kSr];
    return (sr & kSrIec) && (sr & s.cop0[kCause] & 0xFF00);
}

}  // namespace

const ps1_ops Recompiled::kOps = {op_read, op_write, op_exception, op_gte_read, op_gte_write, op_gte_command,
                                  op_verify, op_call};

bool Recompiled::check(const ps1_module* m, std::string* err) {
    if (!m) return *err = "no module", false;
    if (m->abi != PS1_MODULE_ABI) {
        *err = "module ABI " + std::to_string(m->abi) + ", this runtime runs " + std::to_string(PS1_MODULE_ABI);
        return false;
    }
    if ((m->func_count && !m->funcs) || (m->entry_count && !m->entries)) return *err = "module has no tables", false;
    for (uint32_t i = 0; i < m->func_count; ++i) {
        const ps1_func& f = m->funcs[i];
        const uint32_t phys = f.start & 0x1FFFFFFF;
        if (!f.fn || f.start >= f.end || (f.start & 3) || !segment_ok(f.start) || phys >= kRamBytes ||
            f.end - f.start > kRamBytes - phys) {
            *err = "module function " + std::to_string(i) + " isn't in RAM";
            return false;
        }
    }
    for (uint32_t i = 0; i < m->entry_count; ++i) {
        const ps1_entry& e = m->entries[i];
        if (e.func >= m->func_count || (e.addr & 3) || (i && e.addr <= m->entries[i - 1].addr)) {
            *err = "module entry " + std::to_string(i) + " is invalid or out of order";
            return false;
        }
    }
    return true;
}

Recompiled::Recompiled(Interpreter& cpu, Bus& bus, const ps1_module* m, LogFn log, void* user)
    : cpu_(cpu), bus_(bus), m_(m), log_(log), user_(user), lookup_(kRamBytes / 4, 0),
      fn_gen_(m->func_count, kNever), checked_(m->func_count, kNever), ok_(m->func_count, 0),
      noted_(m->func_count, 0) {
    g_.cpu = &cpu_.state();
    g_.ram = bus_.ram();
    g_.scratchpad = bus_.scratchpad();
    g_.fn_gen = fn_gen_.data();
    g_.ops = &kOps;
    g_.user = this;
    for (uint32_t i = 0; i < m_->func_count; ++i) {
        const ps1_func& f = m_->funcs[i];
        const uint32_t lo = f.start & 0x1FFFFF;
        for (uint32_t p = lo >> 12; p <= (lo + (f.end - f.start) - 1) >> 12; ++p) g_.pages.page[p] = 1;
    }
    for (uint32_t i = 0; i < m_->entry_count; ++i) {
        const uint32_t addr = m_->entries[i].addr, phys = addr & 0x1FFFFFFF;
        uint32_t& slot = lookup_[(phys & (kRamBytes - 1)) >> 2];
        if (segment_ok(addr) && phys < kRamBytes && !slot) slot = i + 1;  // a mirror of one: interpreted
    }
    bus_.set_code_pages(&g_.pages);
}

Recompiled::~Recompiled() { bus_.set_code_pages(nullptr); }

uint64_t Recompiled::run(uint64_t count) {
    cpu_.clear_stop();
    CpuState& c = cpu_.state();
    const uint64_t start = c.cycles, deadline = start + count;
    while (c.cycles < deadline && !cpu_.stopped()) {
        if (const ps1_fn fn = enterable()) {
            g_.deadline = deadline;
            g_.exit = 0;
            const uint64_t before = c.cycles;
            fn(&g_);
            if (c.cycles != before) {
                recompiled_cycles_ += c.cycles - before;
                continue;
            }
            // No progress (the deadline is nearer than the block's end, or its first
            // instruction is the interpreter's): one instruction interpreted.
        }
        cpu_.step();
    }
    return c.cycles - start;
}

ps1_fn Recompiled::enterable() {
    const CpuState& c = cpu_.state();
    const uint32_t phys = c.pc & 0x1FFFFFFF;
    if (!segment_ok(c.pc) || phys >= kRamPhys || (c.pc & 3)) return nullptr;  // the BIOS ROM and the rest: never recompiled
    const uint32_t slot = lookup_[(phys & (kRamBytes - 1)) >> 2];
    if (!slot || m_->entries[slot - 1].addr != c.pc) {
        miss(c.pc);
        return nullptr;
    }
    // The interpreter has what recompiled code doesn't: a load or branch in flight, the
    // interrupt check, user mode's address errors.
    if (c.delay_slot || c.load_reg || (c.cop0[kSr] & kSrKuc) || interrupt_pending(c)) return nullptr;
    const uint32_t f = m_->entries[slot - 1].func;
    if (fn_gen_[f] != g_.pages.code_gen && !verify(f)) return nullptr;
    return m_->funcs[f].fn;
}

bool Recompiled::verify(uint32_t func) {
    const uint64_t gen = g_.pages.code_gen;
    if (checked_[func] == gen) return ok_[func];
    const ps1_func& f = m_->funcs[func];
    const uint32_t lo = f.start & (kRamBytes - 1), bytes = f.end - f.start;
    bool changed = checked_[func] == kNever;
    for (uint32_t p = lo >> 12; !changed && p <= (lo + bytes - 1) >> 12; ++p) changed = g_.pages.gen[p] > checked_[func];
    if (changed) {
        ok_[func] = ps1_hash(g_.ram + lo, bytes) == f.hash;
        // Logged once code that matched changes; not before it first matches, as when the
        // BIOS shell runs from the same RAM before the game's EXE is loaded over it.
        if (ok_[func] && !noted_[func]) noted_[func] = 1;
        matched_ |= ok_[func];
        if (!ok_[func] && noted_[func] == 1 && log_) {
            noted_[func] = 2;
            char line[128];
            std::snprintf(line, sizeof line, "recomp: the code at 0x%08x-0x%08x isn't what was recompiled; interpreted (logged once)",
                          f.start, f.end);
            log_(user_, line);
        }
    }
    checked_[func] = gen;
    if (ok_[func]) fn_gen_[func] = gen;
    return ok_[func];
}

// Code run by the interpreter for want of recompiled code: one line where each such run of
// instructions starts, outside the BIOS's own RAM and every function's span. Only once some
// function has matched, so the module's EXE is in RAM: before that it's the BIOS shell.
void Recompiled::miss(uint32_t pc) {
    if (!log_ || !matched_ || missed_.size() > kMissLogLimit) return;
    const uint32_t off = pc & 0x1FFFFF;
    const bool follows = missed_.count(pc - 4) || last_miss_ == pc - 4;
    last_miss_ = pc;
    if (off < kKernelArea || follows || covered(off) || !missed_.insert(pc).second) return;
    char line[128];
    if (missed_.size() > kMissLogLimit) {
        std::snprintf(line, sizeof line, "recomp: more than %u addresses without recompiled code; not logged", kMissLogLimit);
    } else {
        std::snprintf(line, sizeof line, "recomp: no recompiled code at 0x%08x; interpreted (logged once)", pc);
    }
    log_(user_, line);
}

bool Recompiled::covered(uint32_t off) const {
    for (uint32_t i = 0; i < m_->func_count; ++i) {
        const ps1_func& f = m_->funcs[i];
        if (off - (f.start & (kRamBytes - 1)) < f.end - f.start) return true;
    }
    return false;
}

void Recompiled::after_access(uint64_t gen) {
    // Back to the runtime before the next instruction if the interpreter would do something
    // else there: a stop, an interrupt to take, or code that may have changed.
    g_.exit = cpu_.stopped() || interrupt_pending(cpu_.state()) || g_.pages.code_gen != gen;
}

bool Recompiled::op_read(ps1_guest* g, uint32_t addr, uint32_t size, uint32_t* v, uint32_t pc, bool delay) {
    Recompiled& r = self(g);
    const uint64_t gen = g->pages.code_gen;
    const bool ok = r.cpu_.guest_read(addr, size, v, pc, delay);
    r.after_access(gen);
    return ok;
}

bool Recompiled::op_write(ps1_guest* g, uint32_t addr, uint32_t size, uint32_t v, uint32_t pc, bool delay) {
    Recompiled& r = self(g);
    const uint64_t gen = g->pages.code_gen;
    const bool ok = r.cpu_.guest_write(addr, size, v, pc, delay);
    r.after_access(gen);
    return ok;
}

void Recompiled::op_exception(ps1_guest* g, uint32_t code, uint32_t pc, bool delay) {
    self(g).cpu_.guest_exception(static_cast<Exc>(code), pc, delay);
}

uint32_t Recompiled::op_gte_read(ps1_guest* g, uint32_t reg) { return gte_read(g->cpu->gte, reg); }
void Recompiled::op_gte_write(ps1_guest* g, uint32_t reg, uint32_t v) { gte_write(g->cpu->gte, reg, v); }
void Recompiled::op_gte_command(ps1_guest* g, uint32_t word) { gte_command(g->cpu->gte, decode(word)); }
bool Recompiled::op_verify(ps1_guest* g, uint32_t func) { return self(g).verify(func); }

void Recompiled::op_call(ps1_guest* g) {
    if (const ps1_fn fn = self(g).enterable()) fn(g);
}

}  // namespace anqa::ps1
