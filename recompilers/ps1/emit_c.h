// The PS1 recompiler's output (#91, ADR 0021): a module's C source for an analyzed EXE.
//
// Each function becomes a C function over the guest state (runtimes/ps1/recomp/guest.h)
// that does exactly what the interpreter does, instruction by instruction: the same
// registers, memory, exceptions and cycle count. It returns to the runtime whenever it can't
// go on: at a slice's deadline, an exception, an instruction it leaves to the interpreter, a
// jump out of the function, or an interrupt or a stop after an I/O access.
#pragma once

#include "analysis.h"

#include <string>

namespace anqa::ps1::recomp {

std::string emit_c(const Program& p);

}  // namespace anqa::ps1::recomp
