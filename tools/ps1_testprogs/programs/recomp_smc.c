// Recompiler test (#91): code that changes at run time. A copy of add3 in .bss runs from
// there (no recompiled code: interpreted), and seven's own `addiu v0, a0, 7` is patched to 9 while
// it's recompiled: its hash no longer matches, so the interpreter runs it from then on.
// No multiply: lint.py.
extern volatile unsigned __results[];  // ps1.ld

unsigned buf[16];  // .bss: the copy
volatile unsigned five = 5, zero = 0;  // volatile: clang can't work the calls out

__attribute__((noinline)) unsigned add3(unsigned x) { return x + 3; }
__attribute__((noinline)) unsigned seven(unsigned x) { return x + 7; }

int main(void) {
    const volatile unsigned* from = (const volatile unsigned*)add3;
    for (int i = 0; i < 16; i++) buf[i] = from[i];  // add3 is two words; the rest never runs
    __results[0] = ((unsigned (*)(unsigned))buf)(five);  // expect 0 0x00000008
    __results[1] = seven(zero);                            // expect 1 0x00000007
    volatile unsigned* code = (volatile unsigned*)seven;
    for (int i = 0; i < 16; i++) {  // past its prologue: the frame pointer is kept
        if (code[i] == 0x24820007) {    // addiu v0, a0, 7 -> 9
            code[i] = 0x24820009;
            break;
        }
    }
    __results[2] = seven(zero);                            // expect 2 0x00000009
    __results[3] = add3(five);                           // expect 3 0x00000008 (still recompiled)
    return 0;
}
