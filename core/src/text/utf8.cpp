#include "ir/text/utf8.hpp"

namespace ir {
namespace {

constexpr std::uint32_t kReplacement = 0xFFFD;
constexpr std::uint32_t kMaxCodepoint = 0x10FFFF;

constexpr std::uint32_t kCyrillicCapitalA = 0x0410;
constexpr std::uint32_t kCyrillicCapitalYa = 0x042F;
constexpr std::uint32_t kCyrillicLowerYa = 0x044F;
constexpr std::uint32_t kCyrillicCapitalYo = 0x0401;
constexpr std::uint32_t kCyrillicLowerYo = 0x0451;
constexpr std::uint32_t kCyrillicLowerE = 0x0435;

constexpr std::uint32_t kLatinCapitalA = 'A';
constexpr std::uint32_t kLatinCapitalZ = 'Z';

}

Decoded utf8_decode(StringView text, std::size_t offset) noexcept {
    if (offset >= text.size()) {
        return Decoded{kReplacement, 0};
    }
    const auto byte = static_cast<std::uint8_t>(text[offset]);
    if (byte < 0x80) {
        return Decoded{byte, 1};
    }

    std::size_t length = 0;
    std::uint32_t codepoint = 0;
    std::uint32_t minimum = 0;
    if ((byte & 0xE0) == 0xC0) {
        length = 2;
        codepoint = byte & 0x1F;
        minimum = 0x80;
    } else if ((byte & 0xF0) == 0xE0) {
        length = 3;
        codepoint = byte & 0x0F;
        minimum = 0x800;
    } else if ((byte & 0xF8) == 0xF0) {
        length = 4;
        codepoint = byte & 0x07;
        minimum = 0x10000;
    } else {
        return Decoded{kReplacement, 1};
    }

    if (offset + length > text.size()) {
        return Decoded{kReplacement, 1};
    }
    for (std::size_t i = 1; i < length; ++i) {
        const auto continuation = static_cast<std::uint8_t>(text[offset + i]);
        if ((continuation & 0xC0) != 0x80) {
            return Decoded{kReplacement, 1};
        }
        codepoint = (codepoint << 6) | (continuation & 0x3F);
    }


    const bool overlong = codepoint < minimum && length > 1;
    const bool surrogate = codepoint >= 0xD800 && codepoint <= 0xDFFF;
    if (overlong || surrogate || codepoint > kMaxCodepoint) {
        return Decoded{kReplacement, 1};
    }
    return Decoded{codepoint, length};
}

std::size_t utf8_encode(std::uint32_t codepoint, char* buffer) noexcept {
    if (codepoint > kMaxCodepoint || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
        codepoint = kReplacement;
    }
    if (codepoint < 0x80) {
        buffer[0] = static_cast<char>(codepoint);
        return 1;
    }
    if (codepoint < 0x800) {
        buffer[0] = static_cast<char>(0xC0 | (codepoint >> 6));
        buffer[1] = static_cast<char>(0x80 | (codepoint & 0x3F));
        return 2;
    }
    if (codepoint < 0x10000) {
        buffer[0] = static_cast<char>(0xE0 | (codepoint >> 12));
        buffer[1] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        buffer[2] = static_cast<char>(0x80 | (codepoint & 0x3F));
        return 3;
    }
    buffer[0] = static_cast<char>(0xF0 | (codepoint >> 18));
    buffer[1] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
    buffer[2] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    buffer[3] = static_cast<char>(0x80 | (codepoint & 0x3F));
    return 4;
}

bool is_letter(std::uint32_t codepoint) noexcept {
    if ((codepoint >= 'A' && codepoint <= 'Z') || (codepoint >= 'a' && codepoint <= 'z')) {
        return true;
    }
    if (codepoint >= kCyrillicCapitalA && codepoint <= kCyrillicLowerYa) {
        return true;
    }

    if (codepoint == kCyrillicCapitalYo || codepoint == kCyrillicLowerYo) {
        return true;
    }
    if (codepoint >= 0x00C0 && codepoint <= 0x024F) {
        return true;
    }
    return false;
}

bool is_digit(std::uint32_t codepoint) noexcept { return codepoint >= '0' && codepoint <= '9'; }

bool is_space(std::uint32_t codepoint) noexcept {
    return codepoint == ' ' || codepoint == '\t' || codepoint == '\n' || codepoint == '\r' ||
           codepoint == 0x00A0 || codepoint == 0x202F || codepoint == 0x2009;
}

std::uint32_t to_lower(std::uint32_t codepoint) noexcept {
    if (codepoint >= kLatinCapitalA && codepoint <= kLatinCapitalZ) {
        return codepoint + 0x20;
    }
    if (codepoint >= kCyrillicCapitalA && codepoint <= kCyrillicCapitalYa) {
        return codepoint + 0x20;
    }
    if (codepoint == kCyrillicCapitalYo) {
        return kCyrillicLowerYo;
    }
    if (codepoint >= 0x00C0 && codepoint <= 0x00D6) {
        return codepoint + 0x20;
    }
    if (codepoint >= 0x00D8 && codepoint <= 0x00DE) {
        return codepoint + 0x20;
    }
    return codepoint;
}

std::size_t normalize_lower(StringView input, bool fold_yo, char* out,
                            std::size_t out_capacity) noexcept {
    std::size_t written = 0;
    std::size_t offset = 0;
    char encoded[4];
    while (offset < input.size()) {
        const Decoded decoded = utf8_decode(input, offset);
        if (decoded.length == 0) {
            break;
        }
        std::uint32_t codepoint = to_lower(decoded.codepoint);
        if (fold_yo && (codepoint == kCyrillicLowerYo)) {
            codepoint = kCyrillicLowerE;
        }
        const std::size_t length = utf8_encode(codepoint, encoded);
        if (written + length > out_capacity) {
            break;
        }
        for (std::size_t i = 0; i < length; ++i) {
            out[written + i] = encoded[i];
        }
        written += length;
        offset += decoded.length;
    }
    return written;
}

}
