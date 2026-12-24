#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "ir/index/disk_index.hpp"
#include "ir/index/index_builder.hpp"
#include "ir/text/tokenizer.hpp"

namespace {

class TempTree {
public:
    explicit TempTree(const char* name) {
        root_ = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(root_);
    }
    ~TempTree() { std::filesystem::remove_all(root_); }
    TempTree(const TempTree&) = delete;
    TempTree& operator=(const TempTree&) = delete;

    [[nodiscard]] std::string work() const { return (root_ / "work").string(); }
    [[nodiscard]] std::string out() const { return (root_ / "out").string(); }

private:
    std::filesystem::path root_;
};

struct Built {
    ir::BuildStats stats;
};

Built build(TempTree& tree, ir::PostingsStorage storage,
            const std::vector<std::pair<std::string, std::string>>& documents,
            std::size_t segment_bytes = 256u << 20) {
    ir::IndexBuilder builder;
    ir::BuildOptions options;
    options.storage = storage;
    options.segment_bytes = segment_bytes;
    EXPECT_TRUE(builder.open(tree.work().c_str(), options));
    ir::Tokenizer tokenizer;
    for (std::size_t i = 0; i < documents.size(); ++i) {
        const std::string& title = documents[i].first;
        const std::string& text = documents[i].second;
        const ir::Vector<ir::Token>& tokens =
            tokenizer.tokenize(ir::StringView(text.data(), text.size()));
        EXPECT_TRUE(builder.add_document(static_cast<std::uint32_t>(i),
                                         ir::StringView(title.data(), title.size()),
                                         ir::StringView("https://example.org/x"),
                                         ir::StringView("test"), tokens));
    }
    Built result;
    EXPECT_TRUE(builder.finish(tree.out().c_str(), &result.stats));
    return result;
}

}

TEST(IndexBuilder, ProducesReadableIndex) {
    TempTree tree("ir_builder_basic");
    const Built built = build(tree, ir::PostingsStorage::Uncompressed,
                              {{"Первый", "звезда планета"}, {"Второй", "планета комета"}});
    EXPECT_EQ(built.stats.documents, 2u);

    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    EXPECT_EQ(reader.stats().doc_count, 2u);
    const std::vector<ir::Posting> planet = reader.postings(ir::StringView("планета"));
    ASSERT_EQ(planet.size(), 2u);
    EXPECT_EQ(planet[0].document, 0u);
    EXPECT_EQ(planet[1].document, 1u);
}

TEST(IndexBuilder, ForcedSegmentsMergeCorrectly) {

    TempTree tree("ir_builder_segments");
    std::vector<std::pair<std::string, std::string>> documents;
    for (int i = 0; i < 40; ++i) {
        documents.emplace_back("Документ " + std::to_string(i),
                               "общий терм" + std::to_string(i % 7) + " ещё");
    }
    const Built built =
        build(tree, ir::PostingsStorage::Uncompressed, documents, 256);
    EXPECT_GT(built.stats.segments_flushed, 1u);

    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    EXPECT_EQ(reader.stats().doc_count, 40u);
    const std::vector<ir::Posting> common = reader.postings(ir::StringView("общий"));
    ASSERT_EQ(common.size(), 40u);

    for (std::size_t i = 0; i < common.size(); ++i) {
        EXPECT_EQ(common[i].document, i);
    }
}

TEST(IndexBuilder, FrequencyAggregatedAcrossSegments) {
    TempTree tree("ir_builder_freq");
    build(tree, ir::PostingsStorage::Uncompressed,
          {{"А", "звезда звезда звезда"}, {"Б", "звезда"}}, 128);
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    const std::vector<ir::Posting> star = reader.postings(ir::StringView("звезда"));
    ASSERT_EQ(star.size(), 2u);
    EXPECT_EQ(star[0].frequency, 3u);
    EXPECT_EQ(star[1].frequency, 1u);
}

TEST(IndexBuilder, VByteMatchesUncompressedResults) {
    TempTree raw_tree("ir_builder_raw");
    TempTree vbyte_tree("ir_builder_vbyte");
    std::vector<std::pair<std::string, std::string>> documents = {
        {"А", "звезда планета орбита"}, {"Б", "планета комета"}, {"В", "звезда комета комета"}};
    build(raw_tree, ir::PostingsStorage::Uncompressed, documents);
    build(vbyte_tree, ir::PostingsStorage::VByte, documents);

    ir::DiskIndexReader raw;
    ir::DiskIndexReader vbyte;
    ASSERT_TRUE(raw.open(raw_tree.out().c_str()));
    ASSERT_TRUE(vbyte.open(vbyte_tree.out().c_str()));
    ASSERT_EQ(raw.vocabulary().size(), vbyte.vocabulary().size());
    for (const ir::StringView term : raw.vocabulary()) {
        const std::vector<ir::Posting> a = raw.postings(term);
        const std::vector<ir::Posting> b = vbyte.postings(term);
        ASSERT_EQ(a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            EXPECT_EQ(a[i].document, b[i].document);
            EXPECT_EQ(a[i].frequency, b[i].frequency);
        }
    }
}

TEST(IndexBuilder, ForwardIndexSurvivesMerge) {
    TempTree tree("ir_builder_forward");
    build(tree, ir::PostingsStorage::Uncompressed,
          {{"Заголовок один", "слово"}, {"Заголовок два", "слово"}}, 64);
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    const ir::ForwardRecord* first = reader.document(0);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->title, "Заголовок один");
    const ir::ForwardRecord* second = reader.document(1);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second->title, "Заголовок два");
}

TEST(IndexBuilder, EmptyCorpusProducesValidIndex) {
    TempTree tree("ir_builder_empty");
    const Built built = build(tree, ir::PostingsStorage::Uncompressed, {});
    EXPECT_EQ(built.stats.documents, 0u);
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    EXPECT_EQ(reader.stats().doc_count, 0u);
    EXPECT_EQ(reader.vocabulary().size(), 0u);
}

TEST(IndexBuilder, VocabularySortedAfterMerge) {
    TempTree tree("ir_builder_sorted");
    build(tree, ir::PostingsStorage::Uncompressed,
          {{"А", "яблоко банан"}, {"Б", "вишня арбуз"}, {"В", "яблоко вишня"}},
          64);
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    const ir::Vector<ir::StringView>& vocabulary = reader.vocabulary();
    ASSERT_GE(vocabulary.size(), 2u);
    for (std::size_t i = 1; i < vocabulary.size(); ++i) {
        EXPECT_FALSE(vocabulary[i] < vocabulary[i - 1]) << "словарь не отсортирован";
    }
}

TEST(IndexBuilder, TotalTokensCounted) {
    TempTree tree("ir_builder_tokens");
    const Built built = build(tree, ir::PostingsStorage::Uncompressed,
                              {{"А", "один два три"}, {"Б", "четыре пять"}});
    EXPECT_EQ(built.stats.total_tokens, 5u);
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(tree.out().c_str()));
    EXPECT_EQ(reader.stats().total_tokens, 5u);
}
