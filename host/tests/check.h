// check.h: test checks for host and runtime tests (ADR 0009). C++20, no dependencies.
//
//   CHECK(cond)     fails if cond is false
//   CHECK_EQ(a, b)  fails if a != b, and prints both values. Two C strings are compared by
//                   content; integers of mixed signedness are compared by value.
//
// A failed check prints file:line and keeps going. End main() with `return check_result();`.
#pragma once

#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

namespace check_detail {

inline int& failures() { static int count = 0; return count; }

template <class T>
inline constexpr bool is_c_string = std::is_convertible_v<const T&, const char*>;

template <class T>
inline constexpr bool is_plain_int = std::is_integral_v<T> && !std::is_same_v<T, bool> &&
    !std::is_same_v<T, char> && !std::is_same_v<T, wchar_t> && !std::is_same_v<T, char8_t> &&
    !std::is_same_v<T, char16_t> && !std::is_same_v<T, char32_t>;

template <class T>
std::string show(const T& v) {
    if constexpr (std::is_same_v<T, bool>) {
        return v ? "true" : "false";
    } else if constexpr (is_c_string<T>) {
        const char* s = v;
        return s ? "\"" + std::string(s) + "\"" : "NULL";
    } else if constexpr (std::is_same_v<T, std::string>) {
        return "\"" + v + "\"";
    } else if constexpr (std::is_enum_v<T>) {
        return std::to_string(static_cast<long long>(v));
    } else if constexpr (std::is_arithmetic_v<T>) {
        return std::to_string(v);
    } else if constexpr (std::is_pointer_v<T> || std::is_null_pointer_v<T>) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%p", static_cast<const void*>(v));
        return buf;
    } else {
        return "(value)";
    }
}

inline void check_true(bool ok, const char* expr, const char* file, int line) {
    if (ok) return;
    std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", file, line, expr);
    ++failures();
}

template <class A, class B>
void check_eq(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line) {
    bool ok;
    if constexpr (is_c_string<A> && is_c_string<B>) {
        const char* sa = a;
        const char* sb = b;
        ok = sa && sb ? std::strcmp(sa, sb) == 0 : sa == sb;
    } else if constexpr (is_plain_int<A> && is_plain_int<B>) {
        ok = std::cmp_equal(a, b);
    } else {
        ok = a == b;
    }
    if (ok) return;
    std::fprintf(stderr, "%s:%d: CHECK_EQ(%s, %s) failed: %s != %s\n", file, line, ea, eb,
                 show(a).c_str(), show(b).c_str());
    ++failures();
}

}  // namespace check_detail

#define CHECK(cond) ::check_detail::check_true(static_cast<bool>(cond), #cond, __FILE__, __LINE__)
#define CHECK_EQ(a, b) ::check_detail::check_eq((a), (b), #a, #b, __FILE__, __LINE__)

inline int check_failures() { return check_detail::failures(); }

inline int check_result() {
    if (check_failures()) std::fprintf(stderr, "%d check(s) failed\n", check_failures());
    return check_failures() ? 1 : 0;
}
