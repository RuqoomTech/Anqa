// Self-test for check.h.
// No arguments: passing checks count nothing; failing checks are counted and don't stop the test.
// --fail: fails two checks and returns check_result(); ctest expects a non-zero exit (WILL_FAIL).
#include "check.h"

#include <cstring>
#include <string>

static int twice(int v) { return 2 * v; }

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--fail") == 0) {
        CHECK(1 == 2);
        CHECK_EQ(3, 4);
        return check_result();
    }

    const char* text = "abc";
    char copy[] = "abc";  // same content, different address
    CHECK(true);
    CHECK_EQ(2 + 2, 4);
    CHECK_EQ(4u, 4);  // mixed signedness compares by value
    CHECK_EQ(std::string("a"), "a");
    CHECK_EQ(text, copy);
    const char raw[3] = {'a', 'b', 'c'};  // no NUL: compared up to its size only
    CHECK_EQ(raw, "abc");
    const char* none = nullptr;
    CHECK_EQ(none, nullptr);
    int (*fn)(int) = twice;  // function pointers compare and print
    CHECK_EQ(fn, &twice);
    volatile int cell = 0;
    volatile int* vp = &cell;
    CHECK_EQ(vp, &cell);
    if (check_failures() != 0) return 1;

    std::fputs("check_test: the next 6 failures are expected\n", stderr);
    CHECK(false);
    CHECK_EQ(1, 2);
    CHECK_EQ(text, "abd");
    CHECK_EQ(-1, 4294967295u);  // equal bits, different values
    CHECK_EQ(raw, "abcd");      // the array ends before the literal does
    CHECK_EQ(fn, nullptr);
    const int seen = check_failures();
    check_detail::failures() = 0;  // undo the deliberate failures

    CHECK_EQ(seen, 6);  // every one counted, and the test kept going after each
    return check_result();
}
