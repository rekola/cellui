// Compiled as a program that asks for C++17 itself: it builds only if linking cellui raises the standard to the one its
// headers need (the usage requirement on the target).
#include <cellui/Application.h>
#include <cellui/Button.h>

#include <span>

static_assert(__cplusplus >= 202002L, "linking cellui must give the consumer C++20");

namespace {
[[maybe_unused]] int count(std::span<const int> values) { return static_cast<int>(values.size()); }
}  // namespace
