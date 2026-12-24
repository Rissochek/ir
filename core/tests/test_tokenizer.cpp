#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ir/text/tokenizer.hpp"

namespace {


struct Tokenized {
    std::vector<std::string> texts;
    std::vector<ir::TokenKind> kinds;
    std::vector<std::uint32_t> positions;
};

Tokenized run(ir::StringView text, ir::TokenizerOptions options = {}) {
    ir::Tokenizer tokenizer(options);
    const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(text);

    Tokenized result;
    result.texts.reserve(tokens.size());
    for (const ir::Token& token : tokens) {
        result.texts.emplace_back(token.text.data(), token.text.size());
        result.kinds.push_back(token.kind);
        result.positions.push_back(token.position);
    }
    return result;
}

bool contains(const Tokenized& tokens, const std::string& needle) {
    for (const std::string& text : tokens.texts) {
        if (text == needle) {
            return true;
        }
    }
    return false;
}

}

TEST(Tokenizer, EmptyText) {
    EXPECT_TRUE(run("").texts.empty());
}

TEST(Tokenizer, SplitsOnWhitespaceAndPunctuation) {
    const Tokenized tokens = run("Московский авиационный институт, 2026 год.");
    ASSERT_EQ(tokens.texts.size(), 5u);
    EXPECT_EQ(tokens.texts[0], "московский");
    EXPECT_EQ(tokens.texts[1], "авиационный");
    EXPECT_EQ(tokens.texts[2], "институт");
    EXPECT_EQ(tokens.texts[3], "2026");
    EXPECT_EQ(tokens.texts[4], "год");
}

TEST(Tokenizer, CombiningAccentDoesNotSplitWord) {
    const Tokenized tokens = run("зве\u0301зда Со\u0301лнце");
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.texts[0], "звезда");
    EXPECT_EQ(tokens.texts[1], "солнце");
}

TEST(Tokenizer, LowercasesAndFoldsYo) {
    const Tokenized tokens = run("ЁЛКА");
    ASSERT_EQ(tokens.texts.size(), 1u);
    EXPECT_EQ(tokens.texts[0], "елка");
}

TEST(Tokenizer, KeepsYoWhenFoldDisabled) {
    ir::TokenizerOptions options;
    options.fold_yo = false;
    const Tokenized tokens = run("ёлка", options);
    ASSERT_EQ(tokens.texts.size(), 1u);
    EXPECT_EQ(tokens.texts[0], "ёлка");
}

TEST(Tokenizer, SplitsHyphenatedWords) {
    const Tokenized tokens = run("по-моему");
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.texts[0], "по");
    EXPECT_EQ(tokens.texts[1], "моему");
}

TEST(Tokenizer, KeepsHyphenWhenSplittingDisabled) {
    ir::TokenizerOptions options;
    options.split_hyphenated = false;
    const Tokenized tokens = run("по-моему", options);
    ASSERT_EQ(tokens.texts.size(), 1u);
    EXPECT_EQ(tokens.texts[0], "по-моему");
}

TEST(Tokenizer, DropsTokensShorterThanMinLength) {

    const Tokenized tokens = run("я в институте");
    ASSERT_EQ(tokens.texts.size(), 1u);
    EXPECT_EQ(tokens.texts[0], "институте");
}

TEST(Tokenizer, KeepsSingleCharWhenAllowed) {
    ir::TokenizerOptions options;
    options.min_length = 1;
    const Tokenized tokens = run("я в доме", options);
    ASSERT_EQ(tokens.texts.size(), 3u);
    EXPECT_EQ(tokens.texts[0], "я");
}

TEST(Tokenizer, ClassifiesNumbers) {
    const Tokenized tokens = run("2026 год 5");
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.kinds[0], ir::TokenKind::Number);
    EXPECT_EQ(tokens.kinds[1], ir::TokenKind::Word);
}

TEST(Tokenizer, CanDropNumbers) {
    ir::TokenizerOptions options;
    options.drop_numbers = true;
    const Tokenized tokens = run("2026 год 12345 история", options);
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.texts[0], "год");
    EXPECT_EQ(tokens.texts[1], "история");
}

TEST(Tokenizer, MixedDigitsAndLettersStayTogether) {

    const Tokenized tokens = run("5g сети");
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.texts[0], "5g");
}

TEST(Tokenizer, PositionsAreSequential) {
    const Tokenized tokens = run("раз два три четыре");
    ASSERT_EQ(tokens.texts.size(), 4u);
    for (std::size_t i = 0; i < tokens.positions.size(); ++i) {
        EXPECT_EQ(tokens.positions[i], i);
    }
}

TEST(Tokenizer, HandlesQuotesAndDashes) {
    const Tokenized tokens = run("«что где когда» — телепередача");
    ASSERT_EQ(tokens.texts.size(), 4u);
    EXPECT_EQ(tokens.texts[0], "что");
    EXPECT_EQ(tokens.texts[1], "где");
    EXPECT_EQ(tokens.texts[2], "когда");
    EXPECT_EQ(tokens.texts[3], "телепередача");
}

TEST(Tokenizer, HandlesLatinAndCyrillicTogether) {

    const Tokenized tokens = run("Google и Яндекс");
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.texts[0], "google");
    EXPECT_EQ(tokens.texts[1], "яндекс");
}

TEST(Tokenizer, SingleLetterConjunctionIsDroppedByDefault) {
    const Tokenized tokens = run("Google и Яндекс");
    EXPECT_FALSE(contains(tokens, "и"));
}

TEST(Tokenizer, InvalidUtf8DoesNotCrash) {
    const Tokenized tokens = run("слово \xFF слово");
    EXPECT_GE(tokens.texts.size(), 1u);
    EXPECT_TRUE(contains(tokens, "слово"));
}

TEST(Tokenizer, ReusesBufferBetweenCalls) {
    ir::Tokenizer tokenizer;
    const auto& first = tokenizer.tokenize("первый документ");
    ASSERT_EQ(first.size(), 2u);
    EXPECT_EQ(std::string(first[0].text.data(), first[0].text.size()), "первый");

    const auto& second = tokenizer.tokenize("второй документ целиком");
    ASSERT_EQ(second.size(), 3u);
    EXPECT_EQ(std::string(second[0].text.data(), second[0].text.size()), "второй");
}

TEST(Tokenizer, LongTextKeepsAllTokens) {
    const Tokenized tokens = run(
        "информационный поиск это область компьютерных наук которая изучает "
        "поиск информации в больших коллекциях документов");

    EXPECT_EQ(tokens.texts.size(), 13u);
    EXPECT_TRUE(contains(tokens, "информационный"));
    EXPECT_TRUE(contains(tokens, "документов"));
    EXPECT_FALSE(contains(tokens, "в"));
}

TEST(Tokenizer, MinLengthOneKeepsAllWords) {
    ir::TokenizerOptions options;
    options.min_length = 1;
    const Tokenized tokens = run("а и но он она", options);
    EXPECT_EQ(tokens.texts.size(), 5u);
}

TEST(Tokenizer, RepeatedHyphensDoNotProduceEmptyTokens) {
    const Tokenized tokens = run("слово -- другое");
    ASSERT_EQ(tokens.texts.size(), 2u);
    EXPECT_EQ(tokens.texts[0], "слово");
    EXPECT_EQ(tokens.texts[1], "другое");
}

TEST(Tokenizer, OnlyPunctuationProducesNothing) {
    EXPECT_TRUE(run("...---!!! ???").texts.empty());
}


TEST(Tokenizer, StemmingKeepsEarlyTokensValidInLongText) {
    ir::TokenizerOptions options;
    options.stem = true;
    std::string text;
    for (int i = 0; i < 400; ++i) {
        text += "наблюдениями космическими аппаратами исследования ";
    }
    const Tokenized tokens = run(ir::StringView(text.data(), text.size()), options);
    ASSERT_EQ(tokens.texts.size(), 1600u);


    EXPECT_EQ(tokens.texts.front(), "наблюден");
    EXPECT_EQ(tokens.texts[1600 - 4], "наблюден");
    for (const std::string& word : tokens.texts) {
        EXPECT_FALSE(word.empty());
        EXPECT_LE(word.size(), 32u);
    }
}

TEST(Tokenizer, DigitsOnlyTextIsSingleNumber) {
    const Tokenized tokens = run("2026");
    ASSERT_EQ(tokens.texts.size(), 1u);
    EXPECT_EQ(tokens.texts[0], "2026");
    EXPECT_EQ(tokens.kinds[0], ir::TokenKind::Number);
}
