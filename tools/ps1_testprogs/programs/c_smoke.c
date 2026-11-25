// Proves the C path (#80): crt0 clears .bss and calls main, .data is loaded. `result` ends
// as 1 + 2 + 3 + 4 shifted left by `shift`, i.e. 80. No multiply: see lint.py on HI/LO.
unsigned table[4] = {1, 2, 3, 4};         // .data (not static, so it isn't folded away)
unsigned shift = 3;                       // .data
volatile unsigned result;                 // .bss, so 0 until main runs

int main(void) {
    unsigned sum = 0;
    for (int i = 0; i < 4; i++) sum += table[i];
    result = sum << shift;
    return 0;
}
