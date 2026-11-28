// The PS1 Geometry Transformation Engine, coprocessor 2 (#89, ADR 0015): our own, written from
// psx-spx "Geometry Transformation Engine (GTE)". It works on the 64 registers in CpuState::gte
// (data registers 0-31, control registers 32-63), so the interpreter and recompiled code share it.
//
// Registers keep the word last written; gte_read() gives what MFC2, CFC2 and SWC2 see (16-bit
// registers extended, the mirrors, LZCR) and gte_write() does what MTC2, CTC2 and LWC2 do (the
// SXYP push, IRGB to IR1-3, read-only registers). Commands finish at once (no cycle timing).
#pragma once

#include "cpu/mips.h"

#include <array>
#include <cstdint>

namespace anqa::ps1 {

using GteRegs = uint32_t[64];  // CpuState::gte

uint32_t gte_read(const GteRegs& r, uint32_t reg);
void gte_write(GteRegs& r, uint32_t reg, uint32_t v);
// Runs a GTE command (in.op == Op::Gte); GteCmd::None changes nothing.
void gte_command(GteRegs& r, const Insn& in);

// The division's reciprocal table, entries 0-100h, built from psx-spx's formula.
uint8_t gte_unr(uint32_t i);
// RTPS/RTPT's H/SZ3 division by psx-spx's UNR steps: 0-1FFFFh, `*overflow` set when H >= SZ3*2.
// Both inputs are 16-bit; higher bits are ignored.
uint32_t gte_divide(uint32_t h, uint32_t sz3, bool* overflow);

}  // namespace anqa::ps1
