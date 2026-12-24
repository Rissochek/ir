#pragma once

#include <cmath>
#include <cstdint>

namespace ir {


inline double idf_weight(std::uint32_t document_count, std::uint32_t document_frequency) noexcept {
    const double numerator = static_cast<double>(document_count) + 1.0;
    const double denominator = static_cast<double>(document_frequency) + 1.0;
    return std::log2(numerator / denominator) + 1.0;
}


inline double tf_weight(std::uint32_t frequency) noexcept {
    if (frequency == 0) {
        return 0.0;
    }
    return 1.0 + std::log2(static_cast<double>(frequency));
}

}
