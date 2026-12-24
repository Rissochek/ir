#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "ir/index/disk_index.hpp"
#include "ir/search/boolean_search.hpp"
#include "ir/text/tokenizer.hpp"

namespace {

class TempDir {
public:
    explicit TempDir(const char* name) {
        path_ = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(path_);
    }
    ~TempDir() { std::filesystem::remove_all(path_); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    [[nodiscard]] const char* path() const { return path_.c_str(); }

private:
    std::filesystem::path path_;
};


class Fixture {
public:
    explicit Fixture(const char* name, const std::vector<std::pair<std::string, std::string>>& docs)
        : dir_(name) {
        ir::DiskIndexWriter writer;
        ir::DiskIndexOptions options;
        writer.open(dir_.path(), options);
        ir::Tokenizer tokenizer;
        for (std::size_t i = 0; i < docs.size(); ++i) {
            ir::ForwardRecord record;
            record.id = static_cast<std::uint32_t>(i);
            record.title = docs[i].first;
            record.url = "https://example.org/" + std::to_string(i);
            record.source = "test";
            const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(
                ir::StringView(docs[i].second.data(), docs[i].second.size()));
            record.token_count = static_cast<std::uint32_t>(tokens.size());
            writer.add_document(record, tokens);
        }
        writer.finish(nullptr);
        reader_.open(dir_.path());
    }

    [[nodiscard]] ir::SearchResult search(const std::string& query, std::size_t limit = 0) const {
        ir::TokenizerOptions options;
        const ir::BooleanSearcher searcher(reader_, options);
        return searcher.search(ir::StringView(query.data(), query.size()), limit);
    }

    [[nodiscard]] const ir::DiskIndexReader& reader() const { return reader_; }

private:
    TempDir dir_;
    ir::DiskIndexReader reader_;
};

std::vector<std::uint32_t> ids(const ir::SearchResult& result) {
    std::vector<std::uint32_t> out;
    out.reserve(result.hits.size());
    for (const ir::SearchHit& hit : result.hits) {
        out.push_back(hit.document);
    }
    return out;
}

}

TEST(BooleanSearch, IntersectSorted) {
    const std::vector<std::uint32_t> left = {1, 3, 5, 7, 9};
    const std::vector<std::uint32_t> right = {3, 4, 5, 10};
    EXPECT_EQ(ir::intersect_sorted(left, right), (std::vector<std::uint32_t>{3, 5}));
}

TEST(BooleanSearch, IntersectWithEmpty) {
    const std::vector<std::uint32_t> empty;
    const std::vector<std::uint32_t> values = {1, 2, 3};
    EXPECT_TRUE(ir::intersect_sorted(empty, values).empty());
    EXPECT_TRUE(ir::intersect_sorted(values, empty).empty());
}

TEST(BooleanSearch, UnionSorted) {
    const std::vector<std::uint32_t> left = {1, 3, 5};
    const std::vector<std::uint32_t> right = {2, 3, 6};
    EXPECT_EQ(ir::union_sorted(left, right), (std::vector<std::uint32_t>{1, 2, 3, 5, 6}));
}

TEST(BooleanSearch, DifferenceSorted) {
    const std::vector<std::uint32_t> universe = {0, 1, 2, 3, 4};
    const std::vector<std::uint32_t> excluded = {1, 3};
    EXPECT_EQ(ir::difference_sorted(universe, excluded), (std::vector<std::uint32_t>{0, 2, 4}));
}

TEST(BooleanSearch, SingleTerm) {
    Fixture fixture("ir_bool_single", {{"Звёзды", "звезда светит"}, {"Планеты", "планета вращается"}});
    const ir::SearchResult result = fixture.search("звезда");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{0}));
}

TEST(BooleanSearch, AndFindsIntersection) {
    Fixture fixture("ir_bool_and", {{"Оба", "звезда планета"},
                                    {"Только звезда", "звезда"},
                                    {"Только планета", "планета"}});
    const ir::SearchResult result = fixture.search("звезда AND планета");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{0}));
}

TEST(BooleanSearch, OrFindsUnion) {
    Fixture fixture("ir_bool_or", {{"Оба", "звезда планета"},
                                   {"Только звезда", "звезда"},
                                   {"Ничего", "комета"}});
    const ir::SearchResult result = fixture.search("звезда OR планета");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{0, 1}));
}

TEST(BooleanSearch, NotExcludes) {
    Fixture fixture("ir_bool_not", {{"Звезда и планета", "звезда планета"},
                                    {"Только звезда", "звезда"}});
    const ir::SearchResult result = fixture.search("звезда AND NOT планета");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{1}));
}

TEST(BooleanSearch, ImplicitAndWorks) {
    Fixture fixture("ir_bool_implicit", {{"Оба", "звезда планета"}, {"Одно", "звезда"}});
    const ir::SearchResult result = fixture.search("звезда планета");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{0}));
}

TEST(BooleanSearch, UnknownTermGivesEmptyResult) {
    Fixture fixture("ir_bool_unknown", {{"Док", "звезда"}});
    const ir::SearchResult result = fixture.search("квазар");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_TRUE(result.hits.empty());
    EXPECT_EQ(result.candidates, 0u);
}

TEST(BooleanSearch, LimitTruncatesHitsButNotCandidates) {
    Fixture fixture("ir_bool_limit", {{"А", "звезда"}, {"Б", "звезда"}, {"В", "звезда"}});
    const ir::SearchResult result = fixture.search("звезда", 2);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.hits.size(), 2u);
    EXPECT_EQ(result.candidates, 3u);
}

TEST(BooleanSearch, HitsContainMetadata) {
    Fixture fixture("ir_bool_meta", {{"Первая статья", "звезда"}});
    const ir::SearchResult result = fixture.search("звезда");
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.hits.size(), 1u);
    EXPECT_EQ(result.hits[0].title, "Первая статья");
    EXPECT_EQ(result.hits[0].url, "https://example.org/0");
}

TEST(BooleanSearch, InvalidQueryReportsError) {
    Fixture fixture("ir_bool_bad", {{"Док", "звезда"}});
    const ir::SearchResult result = fixture.search("(звезда");
    EXPECT_FALSE(result.ok);
    EXPECT_FALSE(result.error.empty());
}

TEST(BooleanSearch, CaseInsensitiveTerms) {
    Fixture fixture("ir_bool_case", {{"Док", "звезда"}});
    const ir::SearchResult result = fixture.search("ЗВЕЗДА");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.hits.size(), 1u);
}

TEST(BooleanSearch, PhraseRequiresAllTerms) {
    Fixture fixture("ir_bool_phrase", {{"Оба", "черная дыра"}, {"Одно", "черная"}});
    const ir::SearchResult result = fixture.search("\"черная дыра\"");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{0}));
}

TEST(BooleanSearch, NestedExpression) {
    Fixture fixture("ir_bool_nested", {{"A", "альфа бета"}, {"B", "гамма дельта"},
                                       {"C", "альфа гамма"}});
    const ir::SearchResult result = fixture.search("(альфа OR гамма) AND NOT бета");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{1, 2}));
}

TEST(BooleanSearch, NotAloneReturnsComplement) {
    Fixture fixture("ir_bool_complement", {{"A", "звезда"}, {"B", "планета"}});
    const ir::SearchResult result = fixture.search("NOT звезда");
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(ids(result), (std::vector<std::uint32_t>{1}));
}

TEST(BooleanSearch, NotUsesStoredIdsNotPositions) {
    TempDir dir("ir_bool_sparse");
    {
        ir::DiskIndexWriter writer;
        ASSERT_TRUE(writer.open(dir.path(), {}));
        ir::Tokenizer tokenizer;
        const std::pair<std::uint32_t, const char*> documents[] = {
            {100000, "звезда"}, {200000, "планета"}, {300000, "звезда планета"},
        };
        const char* titles[] = {"Звезда", "Планета", "Оба"};
        for (std::size_t i = 0; i < 3; ++i) {
            ir::ForwardRecord record;
            record.id = documents[i].first;
            record.title = titles[i];
            record.url = "https://example.org/" + std::to_string(record.id);
            record.source = "test";
            const ir::Vector<ir::Token>& tokens =
                tokenizer.tokenize(ir::StringView(documents[i].second));
            record.token_count = static_cast<std::uint32_t>(tokens.size());
            ASSERT_TRUE(writer.add_document(record, tokens));
        }
        ASSERT_TRUE(writer.finish(nullptr));
    }
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(dir.path()));
    ir::BooleanSearcher searcher(reader, {});
    const ir::SearchResult complement =
        searcher.search(ir::StringView("NOT звезда"), 0);
    ASSERT_TRUE(complement.ok) << complement.error;
    ASSERT_EQ(ids(complement), (std::vector<std::uint32_t>{200000}));
    EXPECT_EQ(complement.hits[0].title, "Планета");

    const ir::SearchResult difference =
        searcher.search(ir::StringView("звезда && NOT планета"), 0);
    ASSERT_TRUE(difference.ok) << difference.error;
    EXPECT_EQ(ids(difference), (std::vector<std::uint32_t>{100000}));
}

TEST(BooleanSearch, DoubledOperatorsMatchWords) {
    Fixture fixture("ir_bool_doubled", {{"Оба", "звезда планета"},
                                        {"Только звезда", "звезда"},
                                        {"Ничего", "комета"}});
    const ir::SearchResult conjunction = fixture.search("звезда && планета");
    ASSERT_TRUE(conjunction.ok) << conjunction.error;
    EXPECT_EQ(ids(conjunction), (std::vector<std::uint32_t>{0}));
    const ir::SearchResult disjunction = fixture.search("звезда || комета");
    ASSERT_TRUE(disjunction.ok) << disjunction.error;
    EXPECT_EQ(ids(disjunction), (std::vector<std::uint32_t>{0, 1, 2}));
}

TEST(BooleanSearch, ReportsPostingsRead) {
    Fixture fixture("ir_bool_stats", {{"A", "звезда звезда"}, {"B", "звезда"}});
    const ir::SearchResult result = fixture.search("звезда");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.postings_read, 2u);
    EXPECT_GE(result.seconds, 0.0);
}
