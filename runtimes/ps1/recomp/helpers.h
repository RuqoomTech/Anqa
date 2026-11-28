/* What recompiled PS1 code (#91, ADR 0021) inlines: the memory fast path and the operations
 * the interpreter does the same way (runtimes/ps1/cpu/interp.cpp). */
#ifndef ANQA_PS1_HELPERS_H
#define ANQA_PS1_HELPERS_H

#include "guest.h"

#include <string.h>

#define PS1_SR_KUC 0x2u      /* user mode */
#define PS1_SR_ISC 0x10000u  /* cache isolated: stores don't reach memory */

/* RAM (2 MB seen four times in 8 MB) or the scratchpad (not in KSEG1), as the bus maps them;
 * NULL for anything else. */
static inline uint8_t* ps1_at(ps1_guest* g, uint32_t addr) {
    const uint32_t seg = addr >> 29, phys = addr & 0x1FFFFFFFu;
    if (seg != 0 && seg != 4 && seg != 5) return NULL;
    if (phys < 0x800000u) return g->ram + (phys & 0x1FFFFFu);
    if (seg != 5 && phys - 0x1F800000u < 1024u) return g->scratchpad + (phys - 0x1F800000u);
    return NULL;
}

/* The fast path's memory for an access, or NULL: then the runtime does it (I/O, the BIOS,
 * a misaligned address, user mode, an isolated cache). */
static inline const uint8_t* ps1_load_at(ps1_guest* g, const ps1_cpu* c, uint32_t addr, uint32_t size) {
    if ((addr & (size - 1)) || (c->cop0[12] & PS1_SR_KUC)) return NULL;
    return ps1_at(g, addr);
}
static inline uint8_t* ps1_store_at(ps1_guest* g, const ps1_cpu* c, uint32_t addr, uint32_t size) {
    if ((addr & (size - 1)) || (c->cop0[12] & (PS1_SR_KUC | PS1_SR_ISC))) return NULL;
    return ps1_at(g, addr);
}

static inline uint32_t ps1_get8(const uint8_t* p) { return *p; }
static inline uint32_t ps1_get16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }
static inline uint32_t ps1_get32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void ps1_put8(uint8_t* p, uint32_t v) { *p = (uint8_t)v; }
static inline void ps1_put16(uint8_t* p, uint32_t v) { uint16_t h = (uint16_t)v; memcpy(p, &h, 2); }
static inline void ps1_put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }

/* After a fast store: true if it hit a RAM page holding recompiled code, which is then stamped. */
static inline bool ps1_code_hit(ps1_guest* g, uint32_t addr) {
    const uint32_t phys = addr & 0x1FFFFFFFu, page = (phys & 0x1FFFFFu) >> 12;
    if (phys >= 0x800000u || !g->pages.page[page]) return false;
    g->pages.gen[page] = ++g->pages.code_gen;
    return true;
}

static inline void ps1_mult(ps1_cpu* c, uint32_t rs, uint32_t rt) {
    const uint64_t p = (uint64_t)((int64_t)(int32_t)rs * (int32_t)rt);
    c->lo = (uint32_t)p;
    c->hi = (uint32_t)(p >> 32);
}
static inline void ps1_multu(ps1_cpu* c, uint32_t rs, uint32_t rt) {
    const uint64_t p = (uint64_t)rs * rt;
    c->lo = (uint32_t)p;
    c->hi = (uint32_t)(p >> 32);
}
/* psx-spx "Division by zero" for the two cases C leaves undefined. */
static inline void ps1_div(ps1_cpu* c, uint32_t rs, uint32_t rt) {
    const int32_t n = (int32_t)rs, d = (int32_t)rt;
    if (d == 0) {
        c->hi = rs;
        c->lo = n >= 0 ? 0xFFFFFFFFu : 1u;
    } else if (n == INT32_MIN && d == -1) {
        c->hi = 0;
        c->lo = 0x80000000u;
    } else {
        c->lo = (uint32_t)(n / d);
        c->hi = (uint32_t)(n % d);
    }
}
static inline void ps1_divu(ps1_cpu* c, uint32_t rs, uint32_t rt) {
    c->lo = rt ? rs / rt : 0xFFFFFFFFu;
    c->hi = rt ? rs % rt : rs;
}

#endif
