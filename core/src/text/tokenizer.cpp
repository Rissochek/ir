#include "ir/text/tokenizer.hpp"

#include "ir/text/utf8.hpp"

namespace ir {
namespace {


bool is_separator(std::uint32_t codepoint) noexcept {
    if (is_space(codepoint)) {
        return true;
    }
    switch (codepoint) {
        case '.':
        case ',':
        case ';':
        case ':':
        case '!':
        case '?':
        case '(':
        case ')':
        case '[':
        case ']':
        case '{':
        case '}':
        case '"':
        case '\'':
        case '`':
        case 0x00AB:
        case 0x00BB:
        case 0x201C:
        case 0x201D:
        case 0x2018:
        case 0x2019:
        case 0x2014:
        case 0x2013:
        case 0x2026:
        case '/':
        case '\\':
        case '|':
        case '&':
        case '=':
        case '+':
        case '*':
        case '#':
        case '@':
        case '$':
        case '%':
        case '^':
        case '~':
        case '<':
        case '>':
        case '\t':
            return true;
        default:
            return false;
    }
}

bool is_apostrophe(std::uint32_t codepoint) noexcept {
    return codepoint == '\'' || codepoint == 0x2019;
}


bool is_combining_mark(std::uint32_t codepoint) noexcept {
    return (codepoint >= 0x0300 && codepoint <= 0x036F) ||
           (codepoint >= 0x0483 && codepoint <= 0x0489);
}

}

Tokenizer::Tokenizer(TokenizerOptions options) : options_(options) {}

void Tokenizer::ensure_buffer(std::size_t capacity) {

    buffer_.resize(capacity);
}

const Vector<Token>& Tokenizer::tokenize(StringView text) {
    tokens_.clear();
    stem_written_ = 0;


    if (options_.stem) {
        const std::size_t required = text.size() + RussianStemmer::kMaxBytes + 1;
        if (stem_buffer_.size() < required) {
            stem_buffer_.resize(required);
        }
    }
    next_position_ = 0;
    ensure_buffer(text.size());

    std::size_t offset = 0;
    std::size_t written = 0;


    std::size_t token_start = 0;
    enum class State { Idle, Word, Number } state = State::Idle;


    std::uint32_t chars_in_token = 0;

    auto emit = [&](std::size_t start, std::size_t end, std::uint32_t position) {
        flush(StringView(buffer_.data() + start, end - start), chars_in_token, position);
        chars_in_token = 0;
    };

    auto reset = [&]() { state = State::Idle; };

    while (offset < text.size()) {
        const Decoded decoded = utf8_decode(text, offset);
        if (decoded.length == 0) {
            break;
        }
        const std::uint32_t codepoint = decoded.codepoint;

        if (is_combining_mark(codepoint)) {
            offset += decoded.length;
            continue;
        }

        if (is_separator(codepoint)) {
            if (state == State::Word || state == State::Number) {
                emit(token_start, written, next_position_);
            }
            reset();
            offset += decoded.length;
            continue;
        }

        if (codepoint == '-' || codepoint == 0x2010) {

            if (state == State::Word || state == State::Number) {
                if (options_.split_hyphenated) {
                    emit(token_start, written, next_position_);
                    token_start = written;
                    state = State::Idle;
                } else {


                    written += utf8_encode(codepoint, buffer_.data() + written);
                    ++chars_in_token;
                }
            }
            offset += decoded.length;
            continue;
        }

        const bool letter = is_letter(codepoint);
        const bool digit = is_digit(codepoint);
        if (!letter && !digit && !is_apostrophe(codepoint)) {

            if (state == State::Word || state == State::Number) {
                emit(token_start, written, next_position_);
            }
            reset();
            offset += decoded.length;
            continue;
        }

        if (state == State::Idle) {
            token_start = written;
            state = digit ? State::Number : State::Word;
        } else if (state == State::Number && letter) {

            state = State::Word;
        }

        const std::uint32_t lowered = to_lower(codepoint);
        const std::uint32_t final_point =
            (options_.fold_yo && lowered == 0x0451) ? 0x0435 : lowered;
        const std::size_t encoded_length = utf8_encode(final_point, buffer_.data() + written);
        written += encoded_length;
        ++chars_in_token;
        offset += decoded.length;
    }

    if (state == State::Word || state == State::Number) {
        emit(token_start, written, next_position_);
    }

    return tokens_;
}

void Tokenizer::flush(StringView pending, std::uint32_t chars, std::uint32_t position) {
    if (chars < options_.min_length) {
        return;
    }
    bool all_digits = true;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto byte = static_cast<unsigned char>(pending[i]);
        if (byte < 0x80 && !is_digit(byte)) {
            all_digits = false;
            break;
        }
        if (byte >= 0x80) {
            all_digits = false;
            break;
        }
    }
    const TokenKind kind = all_digits ? TokenKind::Number : TokenKind::Word;
    if (all_digits && options_.drop_numbers) {
        return;
    }
    StringView text = pending;
    if (options_.stem) {


        if (stem_buffer_.size() < stem_written_ + RussianStemmer::kMaxBytes) {
            stem_buffer_.resize((stem_written_ + RussianStemmer::kMaxBytes) * 2);
        }
        const std::size_t stem_length =
            stemmer_.stem(pending, stem_buffer_.data() + stem_written_,
                          stem_buffer_.size() - stem_written_);
        if (stem_length > 0) {
            text = StringView(stem_buffer_.data() + stem_written_, stem_length);
            stem_written_ += stem_length;
        }
    }
    Token token;
    token.text = text;
    token.position = position;
    token.length = chars;
    token.kind = kind;
    tokens_.push_back(token);
    ++next_position_;
}

}
