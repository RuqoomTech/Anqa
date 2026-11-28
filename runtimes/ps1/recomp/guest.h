/* What recompiled PS1 code (#91, ADR 0021) and the runtime share: the CPU state, the guest's
 * memory and the calls into the runtime. Plain C, so a game pack's module is C built against
 * this header only, and its layout is the runtime's. */
#ifndef ANQA_PS1_GUEST_H
#define ANQA_PS1_GUEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The R3000A's state: the interpreter's and recompiled code's, the same struct. */
typedef struct ps1_cpu {
    uint32_t gpr[32];
    uint32_t pc;            /* the instruction to run next */
    uint32_t next_pc;
    bool delay_slot;        /* the instruction at pc is in a branch delay slot */
    uint32_t hi, lo;
    uint32_t load_reg, load_value;  /* a load in flight (register 0: none) */
    uint32_t cop0[32];
    uint32_t gte[64];       /* data registers 0-31, control registers 32-63 */
    uint64_t cycles;        /* one per instruction, an exception taken included */
} ps1_cpu;

#define PS1_RAM_PAGES 512u  /* 4 KB pages of the 2 MB of RAM */

/* The RAM pages holding recompiled code. A store to one bumps code_gen and stamps the page
 * with it, so a function whose pages are newer than its last check is hashed again. */
typedef struct ps1_code_pages {
    uint8_t page[PS1_RAM_PAGES];  /* 1: some function's span covers it */
    uint64_t gen[PS1_RAM_PAGES];
    uint64_t code_gen;
} ps1_code_pages;

typedef struct ps1_guest ps1_guest;

/* The runtime's side. pc is the instruction's address, delay whether it's in a delay slot.
 * read and write are the whole access of a load or store the fast path can't do: false means
 * its exception was taken (pc is now the vector). Every call may set exit. */
typedef struct ps1_ops {
    bool (*read)(ps1_guest* g, uint32_t addr, uint32_t size, uint32_t* v, uint32_t pc, bool delay);
    bool (*write)(ps1_guest* g, uint32_t addr, uint32_t size, uint32_t v, uint32_t pc, bool delay);
    void (*exception)(ps1_guest* g, uint32_t code, uint32_t pc, bool delay);  /* CpU: coprocessor 2 */
    uint32_t (*gte_read)(ps1_guest* g, uint32_t reg);
    void (*gte_write)(ps1_guest* g, uint32_t reg, uint32_t v);
    void (*gte_command)(ps1_guest* g, uint32_t word);
    bool (*verify)(ps1_guest* g, uint32_t func);  /* the function's code is still what was compiled */
    void (*call)(ps1_guest* g);                   /* runs recompiled code at cpu->pc if there is any */
} ps1_ops;

struct ps1_guest {
    ps1_cpu* cpu;
    uint64_t deadline;      /* cycles: no block starts that would end past it */
    uint8_t* ram;           /* 2 MB */
    uint8_t* scratchpad;    /* 1 KB */
    ps1_code_pages pages;
    uint64_t* fn_gen;       /* per function: the code_gen it was last verified at */
    uint32_t exit;          /* nonzero: return to the runtime after this instruction */
    const ps1_ops* ops;
    void* user;             /* the runtime's */
};

/* A module: what ps1_recomp writes for one EXE. */
#define PS1_MODULE_ABI 1u

typedef void (*ps1_fn)(ps1_guest* g);

typedef struct ps1_func {
    ps1_fn fn;
    uint32_t start, end;  /* the span hashed: [start, end) */
    uint64_t hash;        /* ps1_hash of those bytes when compiled */
} ps1_func;

typedef struct ps1_entry {
    uint32_t addr;  /* where fn can be entered: its blocks' starts */
    uint32_t func;
} ps1_entry;

typedef struct ps1_module {
    uint32_t abi;
    uint32_t func_count;
    const ps1_func* funcs;
    uint32_t entry_count;  /* sorted by addr */
    const ps1_entry* entries;
} ps1_module;

/* The module's one export. */
#define PS1_MODULE_SYMBOL "anqa_ps1_module"
typedef const ps1_module* (*ps1_module_fn)(void);

/* FNV-1a, 64 bits. */
static inline uint64_t ps1_hash(const uint8_t* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

#ifdef __cplusplus
}
#endif

#endif
