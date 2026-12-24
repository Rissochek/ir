#pragma once

#include <cstdint>

#include "ir/ds/string_view.hpp"

namespace ir {

inline std::uint64_t hash_bytes(StringView text) noexcept {
    constexpr std::uint64_t kOffsetBasis = 1469598103934665603ULL;
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    std::uint64_t hash = kOffsetBasis;
    for (std::size_t i = 0; i < text.size(); ++i) {
        hash ^= static_cast<unsigned char>(text[i]);
        hash *= kPrime;
    }
    return hash;
}

}
