#pragma once

#include <cstddef>

#include "ir/ds/string_view.hpp"

namespace ir {


class RussianStemmer {
public:


    static constexpr std::size_t kMaxBytes = 256;


    std::size_t stem(StringView word, char* out, std::size_t capacity) noexcept;


    StringView stem(StringView word) noexcept;

private:
    char buffer_[kMaxBytes] = {};
};


}
