#pragma once

#include <cstddef>
#include <cstdint>

#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"
#include "ir/text/stemmer.hpp"

namespace ir {

enum class TokenKind : std::uint8_t {
    Word = 0,
    Number = 1,


    Hyphenated = 2,
};

struct Token {
    StringView text;
    std::uint32_t position = 0;
    std::uint32_t length = 0;
    TokenKind kind = TokenKind::Word;
};

struct TokenizerOptions {


    std::size_t min_length = 2;

    bool split_hyphenated = true;

    bool fold_yo = true;

    bool drop_numbers = false;


    bool stem = false;
};


class Tokenizer {
public:
    explicit Tokenizer(TokenizerOptions options = {});


    const Vector<Token>& tokenize(StringView text);

    [[nodiscard]] const TokenizerOptions& options() const noexcept { return options_; }

private:
    void ensure_buffer(std::size_t capacity);
    void flush(StringView pending, std::uint32_t chars, std::uint32_t position);

    TokenizerOptions options_;
    Vector<char> buffer_;


    Vector<char> stem_buffer_;
    std::size_t stem_written_ = 0;
    RussianStemmer stemmer_;
    Vector<Token> tokens_;
    std::uint32_t next_position_ = 0;
};

}
