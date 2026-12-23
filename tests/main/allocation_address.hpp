#pragma once
#include <cstdint>

// Compare allocation identity across ownership changes without keeping a borrow alive.
inline auto allocation_address(const void* data) noexcept -> std::uintptr_t {
    [[unsafe]] { return reinterpret_cast<std::uintptr_t>(data); }
}
