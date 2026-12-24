#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "ir/index/disk_index.hpp"
#include "ir/index/index_builder.hpp"
#include "ir/index/norms.hpp"
#include "ir/search/tfidf.hpp"
#include "ir/search/weighting.hpp"
#include "ir/text/tokenizer.hpp"

namespace {

class TempDirectory {
public:
    explicit TempDirectory(const std::string& name) {
        path_ = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDirectory() { std::filesystem::remove_all(path_); }
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    [[nodiscard]] const char* path() const { return path_.c_str(); }
    [[nodiscard]] std::string sub(const char* name) const { return (path_ / name).string(); }

private:
    std::filesystem::path path_;
};


class CorpusIndex {
public:
    CorpusIndex(const std::string& name,
                const std::vector<std::pair<std::string, std::string>>& documents)
        : temp_(name), index_dir_(temp_.sub("index")), work_dir_(temp_.sub("work")) {
        ir::IndexBuilder builder;
        ir::BuildOptions options;
        if (!builder.open(work_dir_.c_str(), options)) {
            return;
        }
        ir::Tokenizer tokenizer(options_.stem ? options_ : options_);
        for (std::size_t i = 0; i < documents.size(); ++i) {
            const auto& document = documents[i];
            const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(
                ir::StringView(document.second.data(), document.second.size()));
            if (!builder.add_document(static_cast<std::uint32_t>(i + 1),
                                      ir::StringView(document.first.data(), document.first.size()),
                                      ir::StringView(kUrl), ir::StringView("test"), tokens)) {
                return;
            }
        }
        ir::BuildStats stats;
        if (!builder.finish(index_dir_.c_str(), &stats)) {
            return;
        }
        if (!ir::compute_document_norms(index_dir_.c_str(), nullptr)) {
            return;
        }
        opened_ = reader_.open(index_dir_.c_str());
    }

    [[nodiscard]] bool ok() const { return opened_; }
    [[nodiscard]] const ir::DiskIndexReader& reader() const { return reader_; }
    [[nodiscard]] ir::TokenizerOptions options() const { return options_; }
    [[nodiscard]] const std::string& directory() const { return index_dir_; }

private:
    static constexpr const char* kUrl = "https://example.org/doc";

    TempDirectory temp_;
    std::string index_dir_;
    std::string work_dir_;
    ir::DiskIndexReader reader_;
    ir::TokenizerOptions options_;
    bool opened_ = false;
};

}


TEST(TfIdfWeights, IdfGrowsWithRarity) {
    const double rare = ir::idf_weight(1000, 1);
    const double common = ir::idf_weight(1000, 900);
    EXPECT_GT(rare, common);

    EXPECT_GT(common, 0.0);
    EXPECT_GT(ir::idf_weight(1000, 1000), 0.0);
}

TEST(TfIdfWeights, TfSaturates) {
    EXPECT_DOUBLE_EQ(ir::tf_weight(1), 1.0);
    EXPECT_DOUBLE_EQ(ir::tf_weight(0), 0.0);
    EXPECT_GT(ir::tf_weight(2), ir::tf_weight(1));

    const double first_gain = ir::tf_weight(2) - ir::tf_weight(1);
    const double tenth_gain = ir::tf_weight(11) - ir::tf_weight(10);
    EXPECT_GT(first_gain, tenth_gain);
}

TEST(TfIdfRanking, OrdersByScoreNotByDocumentId) {
    CorpusIndex index("ir_tfidf_order", {
        {"Короткий", "звезда звезда звезда"},
        {"Длинный", "звезда планета галактика туманность телескоп обсерватория астрономия"},
    });
    ASSERT_TRUE(index.ok());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult result =
        ranker.search(ir::StringView("звезда"), 0);
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.hits.size(), 2U);


    EXPECT_EQ(result.hits[0].document, 1U);
    EXPECT_GT(result.hits[0].score, result.hits[1].score);
}

TEST(TfIdfRanking, TieBreakIsDeterministic) {
    CorpusIndex index("ir_tfidf_tie", {
        {"Первый", "галактика"},
        {"Второй", "галактика"},
    });
    ASSERT_TRUE(index.ok());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult first = ranker.search(ir::StringView("галактика"), 0);
    const ir::RankedResult second = ranker.search(ir::StringView("галактика"), 0);
    ASSERT_EQ(first.hits.size(), 2U);
    EXPECT_EQ(first.hits[0].document, second.hits[0].document);
    EXPECT_EQ(first.hits[1].document, second.hits[1].document);
    EXPECT_EQ(first.hits[0].document, 1U);
    EXPECT_EQ(first.hits[1].document, 2U);
}

TEST(TfIdfRanking, FreeQueryKeepsPartialMatches) {
    CorpusIndex index("ir_tfidf_soft", {
        {"Оба терма", "звезда планета"},
        {"Только звезда", "звезда"},
    });
    ASSERT_TRUE(index.ok());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult result = ranker.search(ir::StringView("звезда планета"), 0);
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.hits.size(), 2U);

    EXPECT_EQ(result.hits[0].document, 1U);
    EXPECT_EQ(result.hits[1].document, 2U);
    EXPECT_GT(result.hits[0].score, result.hits[1].score);
}

TEST(TfIdfRanking, OperatorsFilterBeforeRanking) {
    CorpusIndex index("ir_tfidf_bool", {
        {"Только звезда", "звезда"},
        {"Оба", "звезда планета"},
        {"Только планета", "планета"},
    });
    ASSERT_TRUE(index.ok());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult result =
        ranker.search(ir::StringView("звезда && NOT планета"), 0);
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(result.hits.size(), 1U);
    EXPECT_EQ(result.hits[0].document, 1U);
    EXPECT_GT(result.hits[0].score, 0.0);
}

TEST(TfIdfRanking, UnknownTermGivesEmptyResult) {
    CorpusIndex index("ir_tfidf_unknown", {{"Звезда", "звезда"}});
    ASSERT_TRUE(index.ok());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult result = ranker.search(ir::StringView("квазар"), 0);
    EXPECT_TRUE(result.ok);
    EXPECT_TRUE(result.hits.empty());
}

TEST(TfIdfRanking, LimitTruncatesAfterSorting) {
    CorpusIndex index("ir_tfidf_limit", {
        {"Первый", "звезда звезда звезда"},
        {"Второй", "звезда звезда"},
        {"Третий", "звезда"},
    });
    ASSERT_TRUE(index.ok());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult result = ranker.search(ir::StringView("звезда"), 2);
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.hits.size(), 2U);
    EXPECT_EQ(result.candidates, 3U);
    EXPECT_GE(result.hits[0].score, result.hits[1].score);
}

TEST(TfIdfRanking, UsesPrecomputedNorms) {
    CorpusIndex index("ir_tfidf_norms", {
        {"Первый", "звезда планета галактика"},
        {"Второй", "звезда"},
    });
    ASSERT_TRUE(index.ok());
    EXPECT_TRUE(index.reader().has_norms());

    EXPECT_GT(index.reader().document_norm(1), 0.0);
    EXPECT_GT(index.reader().document_norm(2), 0.0);

    EXPECT_LT(index.reader().document_norm(2), index.reader().document_norm(1));
}

TEST(TfIdfRanking, NormFallbackWithoutNormsFile) {
    CorpusIndex index("ir_tfidf_fallback", {{"Звезда", "звезда звезда"}});
    ASSERT_TRUE(index.ok());

    std::filesystem::remove(std::filesystem::path(index.directory()) / "norms.bin");
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(index.directory().c_str()));
    EXPECT_FALSE(reader.has_norms());
    EXPECT_GT(reader.document_norm(1), 0.0);
}

TEST(TfIdfRanking, WeightDependsOnDocumentFrequency) {


    CorpusIndex index("ir_tfidf_idf", {
        {"Первый", "звезда квазар"},
        {"Второй", "звезда"},
        {"Третий", "звезда"},
        {"Четвёртый", "звезда"},
    });
    ASSERT_TRUE(index.ok());
    const double idf_common = ir::idf_weight(4, 4);
    const double idf_rare = ir::idf_weight(4, 1);
    EXPECT_GT(idf_rare, idf_common);
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const ir::RankedResult result = ranker.search(ir::StringView("квазар"), 0);
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.hits.size(), 1U);
    EXPECT_EQ(result.hits[0].document, 1U);
}
