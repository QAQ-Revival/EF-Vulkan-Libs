#pragma once
#include <cstdint>
#include <span>

namespace ef {
// The Vulkan bridge hashes the original SPIR-V bytes with zero-seeded
// FNV-1. Keep this separate from the short CRC used by the capture UI.
inline uint64_t module_hash(std::span<const uint32_t> words) {
    uint64_t result=0;
    for (const auto b:std::as_bytes(words)) result=result*0x100000001b3ULL^uint64_t(b);
    return result;
}
}
