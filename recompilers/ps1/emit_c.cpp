#include "emit_c.h"

#include "recomp/guest.h"

#include <cstdarg>
#include <cstdio>
#include <map>

namespace anqa::ps1::recomp {
namespace {

constexpr uint32_t kExcSyscall = 0x08, kExcBp = 0x09, kExcCpU = 0x0B, kExcOv = 0x0C;

std::string format(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}

std::string hex(uint32_t v) { return format("0x%08xu", v); }
std::string reg(uint32_t r) { return r ? format("c->gpr[%u]", r) : "0u"; }

bool is_branch(Flow f) {
    return f == Flow::Branch || f == Flow::Jump || f == Flow::Call || f == Flow::CallCond || f == Flow::JumpReg ||
           f == Flow::CallReg;
}

// Where an instruction is: its block index and, in a delay slot, the pc after it.
struct At {
    uint32_t pc = 0, i = 0;
    bool delay = false;
    std::string next;  // a C expression: the pc that follows it
};

struct Emitter {
    const Program& p;
    const Function& f;
    uint32_t self;
    std::string& out;
    std::set<uint32_t> local;
    uint32_t n = 0;     // the block's instructions
    uint32_t pend = 0;  // the register the previous instruction's load writes; its value is in ld

    Insn at(uint32_t pc) const { return decode(p.image.word(pc)); }
    void line(const std::string& s) { out += "    " + s + "\n"; }
    uint32_t rem(const At& a) const { return n - a.i - 1; }
    std::string less(uint32_t k) const { return k ? format("c->cycles -= %u; ", k) : ""; }
    std::string more(uint32_t k) const { return k ? format("c->cycles += %u; ", k) : ""; }
    std::string commit() const { return pend ? format("c->gpr[%u] = ld; ", pend) : ""; }
    std::string stale(uint32_t fn) const {
        return format("(g->fn_gen[%u] != g->pages.code_gen && !g->ops->verify(g, %u))", fn, fn);
    }

    // Back to the runtime with the instruction at `a` not run: the interpreter runs it.
    std::string exit_before(const At& a) const {
        std::string s = "{ ";
        if (pend) s += format("c->load_reg = %u; c->load_value = ld; ", pend);
        s += format("c->pc = %s; ", hex(a.pc).c_str());
        if (a.delay) s += "c->next_pc = " + a.next + "; c->delay_slot = 1; ";
        else s += format("c->next_pc = %s; ", hex(a.pc + 4).c_str());
        return s + less(rem(a) + 1) + "return; }";
    }
    // Back to the runtime after the load or store `in` at `a` ran, its load (if any) in nv;
    // cycles already counted. The previous load lands: a load or store sets no register itself.
    std::string exit_after(const Insn& in, const At& a) const {
        std::string s = "{ " + commit();
        if (const uint32_t l = load_reg(in)) s += format("c->load_reg = %u; c->load_value = nv; ", l);
        return s + "c->pc = " + a.next + "; c->next_pc = c->pc + 4; return; }";
    }
    // An exception at `a`, raised here.
    std::string raise(const At& a, uint32_t code) const {
        return "{ " + less(rem(a)) + commit() +
               format("g->ops->exception(g, %u, %s, %d); return; }", code, hex(a.pc).c_str(), a.delay);
    }
    std::string cop2(const At& a) const { return "if (!(c->cop0[12] & 0x40000000u)) " + raise(a, kExcCpU); }

    // The slow path's call: `call` returns false when its exception was taken.
    void slow(const Insn& in, const At& a, const std::string& call, const std::string& then) {
        line("    " + less(rem(a)) + "if (!" + call + ") { " + commit() + "return; }");
        line("    if (g->exit) { " + then + exit_after(in, a) + " }");
        if (rem(a)) line("    " + more(rem(a)));
    }

    void load(const Insn& in, const At& a, uint32_t size, const std::string& value) {
        line(format("{ const uint32_t a = %s + %s; const uint8_t* p = ps1_load_at(g, c, a, %u); uint32_t w;",
                    reg(in.rs()).c_str(), hex(static_cast<uint32_t>(in.simm())).c_str(), size));
        line(format("  if (p) w = ps1_get%u(p);", size * 8));
        line("  else {");
        slow(in, a, format("g->ops->read(g, a, %u, &w, %s, %d)", size, hex(a.pc).c_str(), a.delay), value);
        line("  }");
        line("  " + value + " }");
    }

    void store(const Insn& in, const At& a, uint32_t size, const std::string& value) {
        line(format("{ const uint32_t a = %s + %s; uint8_t* p = ps1_store_at(g, c, a, %u); const uint32_t v = %s;",
                    reg(in.rs()).c_str(), hex(static_cast<uint32_t>(in.simm())).c_str(), size, value.c_str()));
        line(format("  if (p) { ps1_put%u(p, v); if (ps1_code_hit(g, a) && %s) { %s%s } }", size * 8,
                    stale(self).c_str(), less(rem(a)).c_str(), exit_after(in, a).c_str()));
        line("  else {");
        slow(in, a, format("g->ops->write(g, a, %u, v, %s, %d)", size, hex(a.pc).c_str(), a.delay), "");
        line("  }");
        line("}");
    }

    void set(uint32_t r, const std::string& v) {
        if (r) line(format("c->gpr[%u] = %s;", r, v.c_str()));
    }

    // A non-branch instruction that recompiled code runs itself.
    void plain(const Insn& in, const At& a) {
        const std::string rs = reg(in.rs()), rt = reg(in.rt());
        const uint32_t rd = in.rd(), t = in.rt(), sa = in.sa();
        const std::string simm = hex(static_cast<uint32_t>(in.simm())), imm = hex(in.imm());
        const std::string pc = hex(a.pc);
        switch (in.op) {
            case Op::Sll: set(rd, format("%s << %u", rt.c_str(), sa)); break;
            case Op::Srl: set(rd, format("%s >> %u", rt.c_str(), sa)); break;
            case Op::Sra: set(rd, format("(uint32_t)((int32_t)%s >> %u)", rt.c_str(), sa)); break;
            case Op::Sllv: set(rd, format("%s << (%s & 31u)", rt.c_str(), rs.c_str())); break;
            case Op::Srlv: set(rd, format("%s >> (%s & 31u)", rt.c_str(), rs.c_str())); break;
            case Op::Srav: set(rd, format("(uint32_t)((int32_t)%s >> (%s & 31u))", rt.c_str(), rs.c_str())); break;
            case Op::Mfhi: set(rd, "c->hi"); break;
            case Op::Mflo: set(rd, "c->lo"); break;
            case Op::Mthi: line("c->hi = " + rs + ";"); break;
            case Op::Mtlo: line("c->lo = " + rs + ";"); break;
            case Op::Mult: line("ps1_mult(c, " + rs + ", " + rt + ");"); break;
            case Op::Multu: line("ps1_multu(c, " + rs + ", " + rt + ");"); break;
            case Op::Div: line("ps1_div(c, " + rs + ", " + rt + ");"); break;
            case Op::Divu: line("ps1_divu(c, " + rs + ", " + rt + ");"); break;
            case Op::Add:
            case Op::Sub:
            case Op::Addi: {
                const bool imm_form = in.op == Op::Addi;
                const char* builtin = in.op == Op::Sub ? "__builtin_sub_overflow" : "__builtin_add_overflow";
                line(format("{ int32_t r; if (%s((int32_t)%s, (int32_t)%s, &r)) %s", builtin, rs.c_str(),
                            imm_form ? simm.c_str() : rt.c_str(), raise(a, kExcOv).c_str()));
                if (const uint32_t d = imm_form ? t : rd) line(format("  c->gpr[%u] = (uint32_t)r;", d));
                line("}");
                break;
            }
            case Op::Addu: set(rd, rs + " + " + rt); break;
            case Op::Subu: set(rd, rs + " - " + rt); break;
            case Op::And: set(rd, rs + " & " + rt); break;
            case Op::Or: set(rd, rs + " | " + rt); break;
            case Op::Xor: set(rd, rs + " ^ " + rt); break;
            case Op::Nor: set(rd, "~(" + rs + " | " + rt + ")"); break;
            // slt x, x is 0, written so: C compilers warn on a self-comparison.
            case Op::Slt: set(rd, in.rs() == in.rt() ? "0u" : "(uint32_t)((int32_t)" + rs + " < (int32_t)" + rt + ")"); break;
            case Op::Sltu: set(rd, in.rs() == in.rt() ? "0u" : "(uint32_t)(" + rs + " < " + rt + ")"); break;
            case Op::Addiu: set(t, rs + " + " + simm); break;
            case Op::Slti: set(t, format("(uint32_t)((int32_t)%s < %d)", rs.c_str(), in.simm())); break;
            case Op::Sltiu: set(t, "(uint32_t)(" + rs + " < " + simm + ")"); break;
            case Op::Andi: set(t, rs + " & " + imm); break;
            case Op::Ori: set(t, rs + " | " + imm); break;
            case Op::Xori: set(t, rs + " ^ " + imm); break;
            case Op::Lui: set(t, hex(in.imm() << 16)); break;
            case Op::Lb: load(in, a, 1, t ? "nv = (uint32_t)(int32_t)(int8_t)w;" : ""); break;
            case Op::Lh: load(in, a, 2, t ? "nv = (uint32_t)(int32_t)(int16_t)w;" : ""); break;
            case Op::Lw: case Op::Lbu: case Op::Lhu:
                load(in, a, in.op == Op::Lw ? 4 : in.op == Op::Lhu ? 2 : 1, t ? "nv = w;" : "");
                break;
            case Op::Lwl:
            case Op::Lwr: {
                // The fast path only (RAM or the scratchpad, kernel mode); the interpreter does the rest.
                line(format("{ const uint32_t a = %s + %s; const uint8_t* p = ps1_load_at(g, c, a & ~3u, 4);",
                            rs.c_str(), simm.c_str()));
                line("  if (!p) " + exit_before(a));
                const std::string old = t && t == pend ? "ld" : rt;
                if (t) {
                    line("  const uint32_t w = ps1_get32(p), sh = (a & 3u) * 8u;");
                    line(in.op == Op::Lwl ? "  nv = (" + old + " & (0x00FFFFFFu >> sh)) | w << (24u - sh);"
                                          : "  nv = (" + old + " & ~(0xFFFFFFFFu >> sh)) | w >> sh;");
                }
                line("}");
                break;
            }
            case Op::Sb: store(in, a, 1, rt); break;
            case Op::Sh: store(in, a, 2, rt); break;
            case Op::Sw: store(in, a, 4, rt); break;
            case Op::Swl:
            case Op::Swr:
                line(format("{ const uint32_t a = %s + %s; uint8_t* p = ps1_store_at(g, c, a & ~3u, 4);",
                            rs.c_str(), simm.c_str()));
                line("  if (!p) " + exit_before(a));
                line("  const uint32_t sh = (a & 3u) * 8u, w = ps1_get32(p), v = " + rt + ";");
                line(in.op == Op::Swl ? "  ps1_put32(p, (w & ~(0xFFFFFFFFu >> (24u - sh))) | v >> (24u - sh));"
                                      : "  ps1_put32(p, (w & ~(0xFFFFFFFFu << sh)) | v << sh);");
                line(format("  if (ps1_code_hit(g, a) && %s) { %s%s }", stale(self).c_str(), less(rem(a)).c_str(),
                            exit_after(in, a).c_str()));
                line("}");
                break;
            case Op::Mfc2:
            case Op::Cfc2:
                line(cop2(a));
                if (t) line(format("nv = g->ops->gte_read(g, %u);", (in.op == Op::Cfc2 ? 32 : 0) + rd));
                break;
            case Op::Mtc2:
            case Op::Ctc2:
                line(cop2(a));
                line(format("g->ops->gte_write(g, %u, %s);", (in.op == Op::Ctc2 ? 32 : 0) + rd, rt.c_str()));
                break;
            case Op::Gte:
                line(cop2(a));
                line(format("g->ops->gte_command(g, %s);", hex(in.word).c_str()));
                break;
            case Op::Lwc2:
                line(cop2(a));
                load(in, a, 4, format("g->ops->gte_write(g, %u, w);", t));
                break;
            case Op::Swc2:
                line(cop2(a));
                store(in, a, 4, format("g->ops->gte_read(g, %u)", t));
                break;
            default:  // flow() sends every other op elsewhere
                line("#error unexpected instruction at " + pc);
                break;
        }
        // The previous load lands now, unless this instruction wrote its register.
        if (pend && set_reg(in) != pend) line(commit());
        pend = 0;
        if (const uint32_t l = load_reg(in)) {
            line("ld = nv;");
            pend = l;
        }
    }

    // On to the code at `target`, known at compile time.
    void edge(uint32_t target) {
        if (local.count(target) && (!pend || !touches(at(target), pend))) {
            // The load can land early: the next instruction neither reads nor writes it.
            line(commit() + format("goto b_%08x;", target));
            return;
        }
        exit_to(hex(target));
    }
    void exit_to(const std::string& target) {
        std::string s = pend ? format("c->load_reg = %u; c->load_value = ld; ", pend) : "";
        line(s + "c->pc = " + target + "; c->next_pc = c->pc + 4; return;");
    }

    void after_call(uint32_t ret) {
        line(format("if (c->pc != %s || c->load_reg || c->delay_slot || g->exit) return;", hex(ret).c_str()));
        if (!local.count(ret)) {
            line("return;");
            return;
        }
        line(format("if %s return;", stale(self).c_str()));
        line(format("goto b_%08x;", ret));
    }

    void call(uint32_t target, uint32_t ret) {
        const auto it = p.function_at.find(target);
        if (it == p.function_at.end() || (pend && touches(at(target), pend))) {
            exit_to(hex(target));
            return;
        }
        if (pend) line(commit());
        pend = 0;
        line(format("c->pc = %s; c->next_pc = %s;", hex(target).c_str(), hex(target + 4).c_str()));
        line(format("if %s return;", stale(it->second).c_str()));
        line(format("f_%08x(g);", target));
        after_call(ret);
    }

    // The branch's own work: its condition, link and target register.
    void branch(const Insn& in, const At& a) {
        const std::string rs = reg(in.rs()), rt = reg(in.rt());
        const int taken = branch_taken(in);
        std::string cond;
        switch (in.op) {
            case Op::Beq: cond = rs + " == " + rt; break;
            case Op::Bne: cond = rs + " != " + rt; break;
            case Op::Blez: cond = "(int32_t)" + rs + " <= 0"; break;
            case Op::Bgtz: cond = "(int32_t)" + rs + " > 0"; break;
            case Op::Bltz: case Op::Bltzal: cond = "(int32_t)" + rs + " < 0"; break;
            case Op::Bgez: case Op::Bgezal: cond = "(int32_t)" + rs + " >= 0"; break;
            case Op::Bc2f: case Op::Bc2t: line(cop2(a)); break;
            case Op::Jr: case Op::Jalr: line("tgt = " + rs + ";"); break;
            default: break;
        }
        if (!cond.empty() && taken == -1) line("tk = " + cond + ";");
        if (in.op == Op::Jal || in.op == Op::Bltzal || in.op == Op::Bgezal) set(31, hex(a.pc + 8));
        if (in.op == Op::Jalr) set(in.rd(), hex(a.pc + 8));
        if (pend && set_reg(in) != pend) line(commit());
        pend = 0;
    }

    std::string resolved(const Insn& in, uint32_t pc) const {
        const uint32_t after = pc + 8;
        switch (flow(in)) {
            case Flow::Branch:
            case Flow::CallCond: {
                const int taken = branch_taken(in);
                const uint32_t t = in.branch_target(pc);
                if (taken == 1) return hex(t);
                if (taken == 0) return hex(after);
                return "(tk ? " + hex(t) + " : " + hex(after) + ")";
            }
            case Flow::Jump:
            case Flow::Call: return hex(in.jump_target(pc));
            default: return "tgt";
        }
    }

    // After the delay slot.
    void terminator(const Insn& in, uint32_t pc) {
        const uint32_t after = pc + 8;
        const int taken = branch_taken(in);
        const uint32_t saved = pend;
        switch (flow(in)) {
            case Flow::Branch:
                if (taken == -1) {
                    line("if (tk) {");
                    edge(in.branch_target(pc));
                    line("}");
                    pend = saved;
                }
                edge(taken == 1 ? in.branch_target(pc) : after);
                break;
            case Flow::Jump: {
                const uint32_t t = in.jump_target(pc);
                if (local.count(t)) edge(t);
                else exit_to(hex(t));  // a tail call
                break;
            }
            case Flow::Call: call(in.jump_target(pc), after); break;
            case Flow::CallCond:
                if (taken != 0) {
                    if (taken == -1) line("if (tk) {");
                    call(in.branch_target(pc), after);
                    if (taken == -1) line("}");
                    pend = saved;
                }
                if (taken != 1) edge(after);
                break;
            case Flow::JumpReg:
                if (in.rs() == 31 || pend) exit_to("tgt");
                else line("c->pc = tgt; goto top;");
                break;
            case Flow::CallReg:
                if (pend) {
                    exit_to("tgt");
                    break;
                }
                line("c->pc = tgt; c->next_pc = tgt + 4;");
                line("g->ops->call(g);");
                after_call(after);
                break;
            default: break;
        }
    }

    void block(const Block& b) {
        n = b.count;
        pend = 0;
        out += format("b_%08x:\n", b.start);
        line(format("if (c->cycles + %u > g->deadline) { c->pc = %s; c->next_pc = %s; return; }", n,
                    hex(b.start).c_str(), hex(b.start + 4).c_str()));
        line(format("c->cycles += %u;", n));
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t pc = b.start + 4 * i;
            const Insn in = at(pc);
            const Flow fl = flow(in);
            const At a{pc, i, false, hex(pc + 4)};
            if (is_branch(fl)) {
                if (i + 1 >= n) {  // its delay slot is outside the image
                    line(exit_before(a));
                    return;
                }
                branch(in, a);
                const Insn ds = at(pc + 4);
                const At d{pc + 4, i + 1, true, resolved(in, pc)};
                if (flow(ds) != Flow::Next) {  // a branch, trap or COP0 op in a delay slot
                    line(exit_before(d));
                    return;
                }
                plain(ds, d);
                terminator(in, pc);
                return;
            }
            if (fl == Flow::Leave || fl == Flow::Stop) {
                line(exit_before(a));
                return;
            }
            if (fl == Flow::Trap) {
                line(raise(a, in.op == Op::Syscall ? kExcSyscall : kExcBp));
                return;
            }
            plain(in, a);
        }
        edge(b.start + 4 * n);
    }

    void function() {
        for (const Block& b : f.blocks) local.insert(b.start);
        out += format("static void f_%08x(ps1_guest* g) {\n", f.start);
        line("ps1_cpu* const c = g->cpu;");
        line("uint32_t ld = 0, nv = 0, tgt = 0;");
        line("int tk = 0;");
        out += "top:\n";
        line("switch (c->pc) {");
        for (const Block& b : f.blocks) line(format("case %s: goto b_%08x;", hex(b.start).c_str(), b.start));
        line("default: c->next_pc = c->pc + 4; return;");
        line("}");
        for (const Block& b : f.blocks) block(b);
        out += "}\n\n";
    }
};

}  // namespace

std::string emit_c(const Program& p) {
    std::string out =
        "/* Generated by ps1_recomp (#91): the recompiled code of one PS1 EXE. Don't edit. */\n"
        "#include \"helpers.h\"\n\n";
    for (const Function& f : p.functions) out += format("static void f_%08x(ps1_guest* g);\n", f.start);
    out += "\n";
    std::map<uint32_t, uint32_t> entries;  // addr -> function; a function's own start wins
    for (uint32_t k = 0; k < p.functions.size(); ++k) {
        const Function& f = p.functions[k];
        Emitter e{p, f, k, out, {}};
        e.function();
        for (const Block& b : f.blocks) {
            const auto [it, added] = entries.emplace(b.start, k);
            if (!added && b.start == f.start) it->second = k;
        }
    }
    out += "static const ps1_func funcs[] = {\n";
    for (const Function& f : p.functions) {
        const uint64_t h = ps1_hash(p.image.bytes.data() + (f.lo - p.image.base), f.hi - f.lo);
        out += format("    {f_%08x, %s, %s, 0x%016llxull},\n", f.start, hex(f.lo).c_str(), hex(f.hi).c_str(),
                      static_cast<unsigned long long>(h));
    }
    out += "};\n\nstatic const ps1_entry entries[] = {\n";
    for (const auto& [addr, k] : entries) out += format("    {%s, %u},\n", hex(addr).c_str(), k);
    out += format(
        "};\n\n"
        "static const ps1_module module = {PS1_MODULE_ABI, %zu, funcs, %zu, entries};\n\n"
        "__attribute__((visibility(\"default\"))) const ps1_module* anqa_ps1_module(void) { return &module; }\n",
        p.functions.size(), entries.size());
    return out;
}

}  // namespace anqa::ps1::recomp
