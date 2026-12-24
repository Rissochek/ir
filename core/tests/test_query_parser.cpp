#include <gtest/gtest.h>

#include <string>

#include "ir/search/query_parser.hpp"
#include "ir/text/tokenizer.hpp"

namespace {

ir::ParsedQuery parse(const std::string& query) {
    ir::TokenizerOptions options;
    return ir::parse_query(ir::StringView(query.data(), query.size()), options);
}

}

TEST(QueryParser, SingleTerm) {
    const ir::ParsedQuery query = parse("звезда");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "звезда");
}

TEST(QueryParser, ImplicitAnd) {
    const ir::ParsedQuery query = parse("звезда планета");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(AND звезда планета)");
}

TEST(QueryParser, ExplicitAnd) {
    const ir::ParsedQuery query = parse("звезда AND планета");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(AND звезда планета)");
}

TEST(QueryParser, OrBindsLooserThanAnd) {
    const ir::ParsedQuery query = parse("альфа AND бета OR гамма");
    ASSERT_TRUE(query.ok) << query.error;

    EXPECT_EQ(ir::query_to_string(query), "(OR (AND альфа бета) гамма)");
}

TEST(QueryParser, ParenthesesOverridePrecedence) {
    const ir::ParsedQuery query = parse("альфа AND (бета OR гамма)");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(AND альфа (OR бета гамма))");
}

TEST(QueryParser, NotAppliesToNextOperand) {
    const ir::ParsedQuery query = parse("NOT звезда");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(NOT звезда)");
}

TEST(QueryParser, NotWithAnd) {
    const ir::ParsedQuery query = parse("планета AND NOT звезда");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(AND планета (NOT звезда))");
}

TEST(QueryParser, AlternativeOperators) {
    const ir::ParsedQuery query = parse("альфа & бета | !гамма");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(OR (AND альфа бета) (NOT гамма))");
}

TEST(QueryParser, DoubledOperatorsAreSingle) {
    const ir::ParsedQuery query = parse("альфа && бета || гамма");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(OR (AND альфа бета) гамма)");
}

TEST(QueryParser, SpaceIsNotAnOperator) {
    EXPECT_FALSE(ir::query_has_operators(ir::StringView("звезда планета")));
    EXPECT_TRUE(ir::query_has_operators(ir::StringView("звезда && планета")));
    EXPECT_TRUE(ir::query_has_operators(ir::StringView("звезда OR планета")));
    EXPECT_TRUE(ir::query_has_operators(ir::StringView("NOT звезда")));
}

TEST(QueryParser, PhraseIsNormalized) {
    const ir::ParsedQuery query = parse("\"Чёрная дыра\"");
    ASSERT_TRUE(query.ok) << query.error;

    EXPECT_EQ(ir::query_to_string(query), "\"черная дыра\"");
}

TEST(QueryParser, TermIsLowercasedAndFolded) {
    const ir::ParsedQuery query = parse("ЁЛКА");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "елка");
}

TEST(QueryParser, UnbalancedParenthesisIsError) {
    const ir::ParsedQuery query = parse("(звезда AND планета");
    EXPECT_FALSE(query.ok);
    EXPECT_FALSE(query.error.empty());
}

TEST(QueryParser, EmptyQueryIsError) {
    const ir::ParsedQuery query = parse("   ");
    EXPECT_FALSE(query.ok);
}

TEST(QueryParser, TrailingOperatorIsError) {
    const ir::ParsedQuery query = parse("звезда AND");
    EXPECT_FALSE(query.ok);
}

TEST(QueryParser, NestedParentheses) {
    const ir::ParsedQuery query = parse("((альфа OR бета) AND (гамма OR дельта))");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(AND (OR альфа бета) (OR гамма дельта))");
}

TEST(QueryParser, RepeatedOrIsLeftAssociative) {
    const ir::ParsedQuery query = parse("альфа OR бета OR гамма");
    ASSERT_TRUE(query.ok) << query.error;
    EXPECT_EQ(ir::query_to_string(query), "(OR (OR альфа бета) гамма)");
}

TEST(QueryParser, ShortTermsAreDropped) {
    const ir::ParsedQuery query = parse("звезда и планета");
    ASSERT_TRUE(query.ok) << query.error;

    EXPECT_EQ(ir::query_to_string(query), "(AND звезда планета)");
}
