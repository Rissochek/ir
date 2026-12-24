#include <gtest/gtest.h>

#include "ir/text/utf8.hpp"

namespace {

std::size_t encode(std::uint32_t codepoint, char* buffer) { return ir::utf8_encode(codepoint, buffer); }

}

TEST(Utf8, DecodesAscii) {
    const ir::StringView text("A");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 'A');
    EXPECT_EQ(d.length, 1u);
}

TEST(Utf8, DecodesTwoByteChar) {

    const ir::StringView text("я");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0x044F);
    EXPECT_EQ(d.length, 2u);
}

TEST(Utf8, DecodesThreeByteChar) {

    const ir::StringView text("€");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0x20AC);
    EXPECT_EQ(d.length, 3u);
}

TEST(Utf8, DecodesFourByteChar) {

    const ir::StringView text("\xF0\x9F\x98\x80");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0x1F600);
    EXPECT_EQ(d.length, 4u);
}

TEST(Utf8, RoundTripForAllBoundaries) {
    const std::uint32_t samples[] = {0x0, 0x7F, 0x80, 0x7FF, 0x800, 0xFFFF, 0x10000, 0x10FFFF};
    for (const std::uint32_t codepoint : samples) {
        char buffer[4];
        const std::size_t length = encode(codepoint, buffer);
        const ir::Decoded d = ir::utf8_decode(ir::StringView(buffer, length), 0);
        EXPECT_EQ(d.codepoint, codepoint) << "codepoint " << codepoint;
        EXPECT_EQ(d.length, length) << "codepoint " << codepoint;
    }
}

TEST(Utf8, TruncatedSequenceIsReplacement) {
    const ir::StringView text("\xD1");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0xFFFD);
    EXPECT_EQ(d.length, 1u);
}

TEST(Utf8, InvalidContinuationIsReplacement) {
    const ir::StringView text("\xD1\x41");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0xFFFD);
    EXPECT_EQ(d.length, 1u);
}

TEST(Utf8, OverlongSequenceRejected) {
    const ir::StringView text("\xC0\xAF");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0xFFFD);
}

TEST(Utf8, SurrogateRejected) {
    const ir::StringView text("\xED\xA0\x80");
    const ir::Decoded d = ir::utf8_decode(text, 0);
    EXPECT_EQ(d.codepoint, 0xFFFD);
}

TEST(Utf8, OffsetOutOfRange) {
    const ir::StringView text("abc");
    const ir::Decoded d = ir::utf8_decode(text, 10);
    EXPECT_EQ(d.length, 0u);
}

TEST(Utf8, ClassifiesCyrillicLetters) {
    EXPECT_TRUE(ir::is_letter(0x0410));
    EXPECT_TRUE(ir::is_letter(0x044F));
    EXPECT_TRUE(ir::is_letter(0x0451));
    EXPECT_TRUE(ir::is_letter(0x0401));
    EXPECT_FALSE(ir::is_letter('1'));
    EXPECT_FALSE(ir::is_letter('.'));
}

TEST(Utf8, ClassifiesSeparators) {
    EXPECT_TRUE(ir::is_space(' '));
    EXPECT_TRUE(ir::is_space('\n'));
    EXPECT_TRUE(ir::is_space(0x00A0));
    EXPECT_FALSE(ir::is_space('.'));
}

TEST(Utf8, LowercasesCyrillic) {
    EXPECT_EQ(ir::to_lower(0x0410), 0x0430);
    EXPECT_EQ(ir::to_lower(0x0401), 0x0451);
    EXPECT_EQ(ir::to_lower('Z'), 'z');
    EXPECT_EQ(ir::to_lower('z'), 'z');
}

TEST(Utf8, NormalizeLowerFoldsYo) {
    char out[64];
    const std::size_t written =
        ir::normalize_lower(ir::StringView("ЁЖИК Ёлка"), true, out, sizeof(out));
    const ir::StringView result(out, written);
    EXPECT_EQ(result, ir::StringView("ежик елка"));
}

TEST(Utf8, NormalizeLowerKeepsYoWhenDisabled) {
    char out[64];
    const std::size_t written =
        ir::normalize_lower(ir::StringView("ЁЖИК"), false, out, sizeof(out));
    const ir::StringView result(out, written);
    EXPECT_EQ(result, ir::StringView("ёжик"));
}

TEST(Utf8, NormalizeLowerRespectsCapacity) {


    char out[5];
    const std::size_t written =
        ir::normalize_lower(ir::StringView("поисковый"), true, out, sizeof(out));
    EXPECT_EQ(written, 4u);
    EXPECT_TRUE(ir::StringView(out, written) == ir::StringView("по"));
}
