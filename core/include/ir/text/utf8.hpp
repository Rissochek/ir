#pragma once

#include <cstddef>
#include <cstdint>

#include "ir/ds/string_view.hpp"

namespace ir {

struct Decoded {
    std::uint32_t codepoint = 0;
    std::size_t length = 0;
};


Decoded utf8_decode(StringView text, std::size_t offset) noexcept;


std::size_t utf8_encode(std::uint32_t codepoint, char* buffer) noexcept;

bool is_letter(std::uint32_t codepoint) noexcept;
bool is_digit(std::uint32_t codepoint) noexcept;
bool is_space(std::uint32_t codepoint) noexcept;


std::uint32_t to_lower(std::uint32_t codepoint) noexcept;


std::size_t normalize_lower(StringView input, bool fold_yo, char* out, std::size_t out_capacity) noexcept;

}
