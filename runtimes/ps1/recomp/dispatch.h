// Running a recompiled module (#91, ADR 0021) with the interpreter: recompiled code wherever
// it can be entered, the interpreter everywhere else (the BIOS, code the module lacks, a
// pending load or delay slot, a pending interrupt) and for whatever recompiled code leaves to
// it. Both work on the same CpuState and count the same cycles, so a run takes the same
// course either way.
#pragma once

#include "cpu/interp.h"
#include "mem/bus.h"
#include "recomp/guest.h"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace anqa::ps1 {

class Recompiled {
public:
    using LogFn = Bus::LogFn;
    // Logs at most this many addresses run by the interpreter for lack of recompiled code.
    static constexpr uint32_t kMissLogLimit = 16;

    // Whether `m` is a module this runtime can run: its ABI, functions and entries.
    static bool check(const ps1_module* m, std::string* err);

    // `m` passed check() and outlives this.
    Recompiled(Interpreter& cpu, Bus& bus, const ps1_module* m, LogFn log = nullptr, void* user = nullptr);
    ~Recompiled();
    Recompiled(const Recompiled&) = delete;
    Recompiled& operator=(const Recompiled&) = delete;

    // As Interpreter::run.
    uint64_t run(uint64_t count);

    uint64_t recompiled_cycles() const { return recompiled_cycles_; }  // cycles run by recompiled code

private:
    ps1_fn enterable();
    bool verify(uint32_t func);
    void after_access(uint64_t gen);
    void miss(uint32_t pc);
    bool covered(uint32_t ram_offset) const;  // inside some function's span

    static Recompiled& self(ps1_guest* g) { return *static_cast<Recompiled*>(g->user); }
    static bool op_read(ps1_guest* g, uint32_t addr, uint32_t size, uint32_t* v, uint32_t pc, bool delay);
    static bool op_write(ps1_guest* g, uint32_t addr, uint32_t size, uint32_t v, uint32_t pc, bool delay);
    static void op_exception(ps1_guest* g, uint32_t code, uint32_t pc, bool delay);
    static uint32_t op_gte_read(ps1_guest* g, uint32_t reg);
    static void op_gte_write(ps1_guest* g, uint32_t reg, uint32_t v);
    static void op_gte_command(ps1_guest* g, uint32_t word);
    static bool op_verify(ps1_guest* g, uint32_t func);
    static void op_call(ps1_guest* g);
    static const ps1_ops kOps;

    Interpreter& cpu_;
    Bus& bus_;
    const ps1_module* m_;
    LogFn log_;
    void* user_;
    ps1_guest g_{};
    std::vector<uint32_t> lookup_;    // per RAM word: an entry's index + 1, or 0
    std::vector<uint64_t> fn_gen_;    // g_.fn_gen
    std::vector<uint64_t> checked_;   // per function: the code_gen it was last checked at
    std::vector<uint8_t> ok_;         // per function: it matched its hash then
    std::vector<uint8_t> noted_;      // per function: 1 it has matched, 2 a mismatch after that was logged
    std::unordered_set<uint32_t> missed_;
    uint32_t last_miss_ = 0;
    bool matched_ = false;            // some function has matched its hash
    uint64_t recompiled_cycles_ = 0;
};

}  // namespace anqa::ps1
