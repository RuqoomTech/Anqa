// Proves the toolchain builds C++20 and ctest runs it. Replaced by real host tests in Phase 1.
#include <array>
#include <concepts>
#include <cstdio>
#include <span>

template <std::integral T>
consteval T square(T v) { return v * v; }

static int sum(std::span<const int> values) {
  int total = 0;
  for (int v : values) total += v;
  return total;
}

int main() {
  int failures = 0;
  constexpr std::array<int, 4> values{1, 2, 3, 4};

  if (sum(values) != 10) {
    std::fprintf(stderr, "FAIL: span sum = %d, expected 10\n", sum(values));
    ++failures;
  }
  static_assert(square(7) == 49);
  if constexpr (!std::same_as<decltype(square(3u)), unsigned>) {
    std::fprintf(stderr, "FAIL: concept-constrained return type\n");
    ++failures;
  }

  if (failures == 0) std::puts("host_smoke_test: OK");
  return failures == 0 ? 0 : 1;
}
