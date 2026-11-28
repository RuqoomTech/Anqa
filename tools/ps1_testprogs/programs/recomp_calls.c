// Recompiler test (#91): what C code makes of control flow. A dense switch (clang -O2 makes a
// jump table: jr through a table in .rodata), recursion and mutual recursion (jal into the
// same functions, deep), and calls through function pointers (jalr). f_neg is only ever
// reached through a pointer, so the recompiler can't know it as a function: it's interpreted.
// The inputs are volatile, so nothing is worked out at compile time. No multiply: lint.py.
extern volatile unsigned __results[];  // ps1.ld

volatile unsigned ks[9] = {0, 1, 2, 3, 4, 5, 6, 7, 9};
volatile unsigned xs[9] = {10, 0x0F, 5, 9, 0, 10, 1, 0x1234, 1};
volatile unsigned n_fib = 15, n_even[2] = {25, 40}, which[3] = {0, 1, 2};

__attribute__((noinline)) unsigned pick(unsigned k, unsigned x) {
    switch (k) {
        case 0: return x + 1;
        case 1: return x ^ 0x55;
        case 2: return x << 3;
        case 3: return x >> 1;
        case 4: return ~x;
        case 5: return x - 7;
        case 6: return x | 0x100;
        case 7: return x & 0xF0;
        default: return 0xDEAD;
    }
}

__attribute__((noinline)) unsigned fib(unsigned n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

__attribute__((noinline)) unsigned is_odd(unsigned n);
__attribute__((noinline)) unsigned is_even(unsigned n) { return n == 0 ? 1 : is_odd(n - 1); }
__attribute__((noinline)) unsigned is_odd(unsigned n) { return n == 0 ? 0 : is_even(n - 1); }

__attribute__((noinline)) unsigned f_inc(unsigned x) { return x + 1; }
__attribute__((noinline)) unsigned f_dbl(unsigned x) { return x + x; }
__attribute__((noinline)) unsigned f_neg(unsigned x) { return 0 - x; }
unsigned (*volatile ops[3])(unsigned) = {f_inc, f_dbl, f_neg};

int main(void) {
    for (int i = 0; i < 9; i++) __results[i] = pick(ks[i], xs[i]);
    // expect 0 0x0000000b
    // expect 1 0x0000005a
    // expect 2 0x00000028
    // expect 3 0x00000004
    // expect 4 0xffffffff
    // expect 5 0x00000003
    // expect 6 0x00000101
    // expect 7 0x00000030
    // expect 8 0x0000dead
    __results[9] = fib(n_fib);          // expect 9 0x00000262
    __results[10] = is_even(n_even[0]); // expect 10 0x00000000
    __results[11] = is_even(n_even[1]); // expect 11 0x00000001
    __results[12] = f_inc(f_dbl(1));    // expect 12 0x00000003 (direct calls too)
    for (int i = 0; i < 3; i++) __results[13 + i] = ops[which[i]](i + 1);
    // expect 13 0x00000002
    // expect 14 0x00000004
    // expect 15 0xfffffffd
    return 0;
}
