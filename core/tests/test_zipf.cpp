#include <gtest/gtest.h>

#include <cmath>
#include <string>

#include "ir/stats/zipf.hpp"
#include "ir/text/tokenizer.hpp"

TEST(FrequencyTable, EmptyTable) {
    ir::FrequencyTable table;
    EXPECT_EQ(table.size(), 0u);
    EXPECT_EQ(table.total_tokens(), 0u);
    EXPECT_TRUE(table.ranked().empty());
}

TEST(FrequencyTable, CountsRepeatedTerms) {
    ir::FrequencyTable table;
    table.add(ir::StringView("звезда"));
    table.add(ir::StringView("звезда"));
    table.add(ir::StringView("планета"));
    EXPECT_EQ(table.size(), 2u);
    EXPECT_EQ(table.total_tokens(), 3u);
    const std::uint64_t* count = table.counts().find(ir::StringView("звезда"));
    ASSERT_NE(count, nullptr);
    EXPECT_EQ(*count, 2u);
}

TEST(FrequencyTable, OwningKeysSurviveTokenizerBuffer) {


    ir::Tokenizer tokenizer;
    ir::FrequencyTable table;
    {
        const ir::Vector<ir::Token>& tokens = tokenizer.tokenize("звезда планета");
        table.add_document(tokens);
    }
    {
        const ir::Vector<ir::Token>& tokens = tokenizer.tokenize("звезда комета");
        table.add_document(tokens);
    }
    const std::uint64_t* star = table.counts().find(ir::StringView("звезда"));
    ASSERT_NE(star, nullptr);
    EXPECT_EQ(*star, 2u);
    const std::uint64_t* planet = table.counts().find(ir::StringView("планета"));
    ASSERT_NE(planet, nullptr);
    EXPECT_EQ(*planet, 1u);
}

TEST(FrequencyTable, RankedIsSortedByFrequencyDescending) {
    ir::FrequencyTable table;
    for (int i = 0; i < 5; ++i) {
        table.add(ir::StringView("частый"));
    }
    for (int i = 0; i < 3; ++i) {
        table.add(ir::StringView("средний"));
    }
    table.add(ir::StringView("редкий"));

    const ir::Vector<ir::TermFrequency> ranked = table.ranked();
    ASSERT_EQ(ranked.size(), 3u);
    EXPECT_EQ(ranked[0].frequency, 5u);
    EXPECT_EQ(ranked[1].frequency, 3u);
    EXPECT_EQ(ranked[2].frequency, 1u);
}

TEST(FrequencyTable, EqualFrequenciesAreOrderedAlphabetically) {
    ir::FrequencyTable table;
    table.add(ir::StringView("второй"));
    table.add(ir::StringView("первый"));
    const ir::Vector<ir::TermFrequency> ranked = table.ranked();
    ASSERT_EQ(ranked.size(), 2u);
    EXPECT_EQ(ranked[0].term, ir::StringView("второй"));
    EXPECT_EQ(ranked[1].term, ir::StringView("первый"));
}

TEST(FrequencyTable, TotalCountsEveryToken) {
    ir::FrequencyTable table;
    table.add(ir::StringView("a"), 10);
    table.add(ir::StringView("b"), 5);
    EXPECT_EQ(table.total_tokens(), 15u);
    EXPECT_EQ(table.size(), 2u);
}

TEST(Zipf, FitOnSyntheticPowerLaw) {

    ir::Vector<ir::TermFrequency> ranked;
    for (std::size_t rank = 1; rank <= 1000; ++rank) {
        ir::TermFrequency item;
        static const std::string dummy = "term";
        item.term = ir::StringView(dummy.data(), dummy.size());
        item.frequency = static_cast<std::uint64_t>(1'000'000.0 / static_cast<double>(rank));
        ranked.push_back(item);
    }
    const ir::ZipfFit fit = ir::fit_zipf(ranked, 1, 1000);
    EXPECT_NEAR(fit.slope, -1.0, 0.01);
    EXPECT_EQ(fit.points, 1000u);
    EXPECT_NEAR(std::exp(fit.intercept), 1'000'000.0, 1000.0);
}

TEST(Zipf, FitRespectsRankWindow) {
    ir::Vector<ir::TermFrequency> ranked;
    static const std::string dummy = "t";
    for (std::size_t rank = 1; rank <= 100; ++rank) {
        ir::TermFrequency item;
        item.term = ir::StringView(dummy.data(), dummy.size());
        item.frequency = static_cast<std::uint64_t>(10'000.0 / static_cast<double>(rank));
        ranked.push_back(item);
    }
    const ir::ZipfFit fit = ir::fit_zipf(ranked, 10, 50);
    EXPECT_EQ(fit.points, 41u);
    EXPECT_NEAR(fit.slope, -1.0, 0.01);
}

TEST(Zipf, FitRejectsTooFewPoints) {
    ir::Vector<ir::TermFrequency> ranked;
    static const std::string dummy = "t";
    ir::TermFrequency item;
    item.term = ir::StringView(dummy.data(), dummy.size());
    item.frequency = 5;
    ranked.push_back(item);
    const ir::ZipfFit fit = ir::fit_zipf(ranked, 1, 1);
    EXPECT_EQ(fit.points, 0u);
}

TEST(Zipf, CoverageOfTopTerms) {
    ir::Vector<ir::TermFrequency> ranked;
    static const std::string dummy = "t";
    const std::uint64_t frequencies[] = {50, 30, 20};
    for (const std::uint64_t frequency : frequencies) {
        ir::TermFrequency item;
        item.term = ir::StringView(dummy.data(), dummy.size());
        item.frequency = frequency;
        ranked.push_back(item);
    }
    EXPECT_DOUBLE_EQ(ir::coverage(ranked, 1, 100), 0.5);
    EXPECT_DOUBLE_EQ(ir::coverage(ranked, 2, 100), 0.8);
    EXPECT_DOUBLE_EQ(ir::coverage(ranked, 10, 100), 1.0);
    EXPECT_DOUBLE_EQ(ir::coverage(ranked, 1, 0), 0.0);
}

TEST(Zipf, HeapLawOnRealisticText) {

    const char* text =
        "астрономия звезда планета орбита галактика телескоп наблюдение "
        "звезда планета орбита звезда планета звезда небо небо небо "
        "комета астероид спутник космос космос космос космос";
    ir::Tokenizer tokenizer;
    ir::FrequencyTable table;
    table.add_document(tokenizer.tokenize(ir::StringView(text)));
    const ir::ZipfFit fit = ir::fit_zipf(table.ranked(), 1, 0);
    EXPECT_LT(fit.slope, 0.0);
    EXPECT_GT(fit.slope, -3.0);
}
