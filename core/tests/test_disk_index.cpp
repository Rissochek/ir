#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "ir/index/disk_index.hpp"
#include "ir/text/tokenizer.hpp"

namespace {


class TempIndex {
public:
    explicit TempIndex(const char* name) {
        path_ = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(path_);
    }
    ~TempIndex() { std::filesystem::remove_all(path_); }

    TempIndex(const TempIndex&) = delete;
    TempIndex& operator=(const TempIndex&) = delete;

    [[nodiscard]] const char* path() const { return path_.c_str(); }
    [[nodiscard]] std::uint64_t file_size(const char* name) const {
        const auto file = path_ / name;
        return std::filesystem::exists(file) ? std::filesystem::file_size(file) : 0;
    }

private:
    std::filesystem::path path_;
};

ir::ForwardRecord make_doc(std::uint32_t id, const std::string& title) {
    ir::ForwardRecord record;
    record.id = id;
    record.title = title;
    record.url = "https://example.org/" + std::to_string(id);
    record.source = "test";
    return record;
}

struct BuildResult {
    ir::DiskIndexStats stats;
};

BuildResult build(const char* directory, ir::PostingsStorage storage,
                  const std::vector<std::pair<std::string, std::string>>& documents) {
    ir::DiskIndexWriter writer;
    ir::DiskIndexOptions options;
    options.storage = storage;
    EXPECT_TRUE(writer.open(directory, options));
    ir::Tokenizer tokenizer;
    for (std::size_t i = 0; i < documents.size(); ++i) {
        ir::ForwardRecord record = make_doc(static_cast<std::uint32_t>(i), documents[i].first);
        const ir::Vector<ir::Token>& tokens =
            tokenizer.tokenize(ir::StringView(documents[i].second.data(), documents[i].second.size()));
        record.token_count = static_cast<std::uint32_t>(tokens.size());
        EXPECT_TRUE(writer.add_document(record, tokens));
    }
    BuildResult result;
    EXPECT_TRUE(writer.finish(&result.stats));
    return result;
}

}

TEST(DiskIndex, FilesAreCreated) {
    TempIndex temp("ir_disk_index_files");
    build(temp.path(), ir::PostingsStorage::Uncompressed,
          {{"Первый", "астрономия звезда"}});
    EXPECT_GT(temp.file_size("index.meta"), 0u);
    EXPECT_GT(temp.file_size("terms.bin"), 0u);
    EXPECT_GT(temp.file_size("postings.bin"), 0u);
    EXPECT_GT(temp.file_size("docs.bin"), 0u);
}

TEST(DiskIndex, RoundTripPostings) {
    TempIndex temp("ir_disk_index_roundtrip");
    const BuildResult built = build(temp.path(), ir::PostingsStorage::Uncompressed,
                                    {{"Первый", "звезда планета"},
                                     {"Второй", "звезда звезда звезда"},
                                     {"Третий", "планета"}});

    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    EXPECT_EQ(reader.stats().doc_count, 3u);
    EXPECT_EQ(reader.stats().posting_count, built.stats.posting_count);

    const std::vector<ir::Posting> star = reader.postings(ir::StringView("звезда"));
    ASSERT_EQ(star.size(), 2u);
    EXPECT_EQ(star[0].document, 0u);
    EXPECT_EQ(star[0].frequency, 1u);
    EXPECT_EQ(star[1].document, 1u);
    EXPECT_EQ(star[1].frequency, 3u);
}

TEST(DiskIndex, VocabularyIsSorted) {
    TempIndex temp("ir_disk_index_sorted");
    build(temp.path(), ir::PostingsStorage::Uncompressed,
          {{"Док", "яблоко банан вишня"}});
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    const ir::Vector<ir::StringView>& vocabulary = reader.vocabulary();
    ASSERT_EQ(vocabulary.size(), 3u);
    for (std::size_t i = 1; i < vocabulary.size(); ++i) {
        EXPECT_FALSE(vocabulary[i] < vocabulary[i - 1]) << "словарь не отсортирован на " << i;
    }
}

TEST(DiskIndex, UnknownTermReturnsEmpty) {
    TempIndex temp("ir_disk_index_unknown");
    build(temp.path(), ir::PostingsStorage::Uncompressed, {{"Док", "звезда"}});
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    EXPECT_TRUE(reader.postings(ir::StringView("нетакого")).empty());
}

TEST(DiskIndex, ForwardIndexRestoresMetadata) {
    TempIndex temp("ir_disk_index_forward");
    build(temp.path(), ir::PostingsStorage::Uncompressed,
          {{"Заголовок", "текст"}, {"Второй заголовок", "ещё текст"}});
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    const ir::ForwardRecord* document = reader.document(1);
    ASSERT_NE(document, nullptr);
    EXPECT_EQ(document->title, "Второй заголовок");
    EXPECT_EQ(document->url, "https://example.org/1");
    EXPECT_EQ(document->source, "test");
}

TEST(DiskIndex, MissingDocumentReturnsNull) {
    TempIndex temp("ir_disk_index_missing_doc");
    build(temp.path(), ir::PostingsStorage::Uncompressed, {{"Один", "слово"}});
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    EXPECT_EQ(reader.document(99), nullptr);
}


TEST(DiskIndex, SparseDocumentIdsKeepMetadata) {
    TempIndex temp("ir_disk_index_sparse_ids");
    ir::DiskIndexWriter writer;
    ir::DiskIndexOptions options;
    ASSERT_TRUE(writer.open(temp.path(), options));
    ir::Tokenizer tokenizer;

    const std::vector<std::pair<std::uint32_t, std::string>> documents = {
        {9041, "Астрономия"}, {15123, "Звезда"}, {27001, "Галактика"}};
    for (const auto& [id, title] : documents) {
        ir::ForwardRecord record = make_doc(id, title);
        const ir::Vector<ir::Token>& tokens =
            tokenizer.tokenize(ir::StringView(title.data(), title.size()));
        ASSERT_TRUE(writer.add_document(record, tokens));
    }
    ir::DiskIndexStats stats;
    ASSERT_TRUE(writer.finish(&stats));

    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    for (const auto& [id, title] : documents) {
        const ir::ForwardRecord* document = reader.document(id);
        ASSERT_NE(document, nullptr) << "нет документа с id " << id;
        EXPECT_EQ(document->title, title);
        EXPECT_EQ(document->url, "https://example.org/" + std::to_string(id));
    }
    EXPECT_EQ(reader.document(1), nullptr);
}

TEST(DiskIndex, VByteSizeIsSmallerThanRaw) {
    TempIndex raw("ir_disk_index_raw_size");
    TempIndex compressed("ir_disk_index_vbyte_size");
    std::vector<std::pair<std::string, std::string>> documents;
    for (int i = 0; i < 200; ++i) {
        documents.emplace_back("Документ " + std::to_string(i),
                               "звезда планета орбита телескоп наблюдение " +
                                   std::to_string(i));
    }
    const BuildResult raw_result = build(raw.path(), ir::PostingsStorage::Uncompressed, documents);
    const BuildResult compressed_result =
        build(compressed.path(), ir::PostingsStorage::VByte, documents);

    EXPECT_LT(compressed_result.stats.postings_size, raw_result.stats.postings_size);
    EXPECT_DOUBLE_EQ(static_cast<double>(compressed_result.stats.posting_count),
                     static_cast<double>(raw_result.stats.posting_count));
}

TEST(DiskIndex, VByteRoundTripMatchesRaw) {
    TempIndex raw("ir_disk_index_cmp_raw");
    TempIndex compressed("ir_disk_index_cmp_vbyte");
    std::vector<std::pair<std::string, std::string>> documents = {
        {"Первый", "звезда звезда планета"},
        {"Второй", "планета орбита"},
        {"Третий", "звезда орбита орбита орбита"},
        {"Четвёртый", "телескоп"},
    };
    build(raw.path(), ir::PostingsStorage::Uncompressed, documents);
    build(compressed.path(), ir::PostingsStorage::VByte, documents);

    ir::DiskIndexReader raw_reader;
    ir::DiskIndexReader compressed_reader;
    ASSERT_TRUE(raw_reader.open(raw.path()));
    ASSERT_TRUE(compressed_reader.open(compressed.path()));

    for (const ir::StringView term : raw_reader.vocabulary()) {
        const std::vector<ir::Posting> raw_list = raw_reader.postings(term);
        const std::vector<ir::Posting> compressed_list = compressed_reader.postings(term);
        ASSERT_EQ(raw_list.size(), compressed_list.size());
        for (std::size_t i = 0; i < raw_list.size(); ++i) {
            EXPECT_EQ(raw_list[i].document, compressed_list[i].document);
            EXPECT_EQ(raw_list[i].frequency, compressed_list[i].frequency);
        }
    }
}

TEST(DiskIndex, RepeatedBuildIsDeterministic) {
    TempIndex first("ir_disk_index_det_a");
    TempIndex second("ir_disk_index_det_b");
    std::vector<std::pair<std::string, std::string>> documents = {
        {"А", "звезда планета"}, {"Б", "планета комета"}, {"В", "комета звезда"}};
    const BuildResult a = build(first.path(), ir::PostingsStorage::Uncompressed, documents);
    const BuildResult b = build(second.path(), ir::PostingsStorage::Uncompressed, documents);
    EXPECT_EQ(a.stats.terms_size, b.stats.terms_size);
    EXPECT_EQ(a.stats.postings_size, b.stats.postings_size);
    EXPECT_EQ(a.stats.docs_size, b.stats.docs_size);
}

TEST(DiskIndex, AverageTermLengthIsInCharacters) {
    TempIndex temp("ir_disk_index_avg_term");
    build(temp.path(), ir::PostingsStorage::Uncompressed, {{"Док", "звезда"}});
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));

    EXPECT_DOUBLE_EQ(reader.stats().average_term_chars, 6.0);
    EXPECT_DOUBLE_EQ(reader.stats().average_term_bytes, 12.0);
}

TEST(DiskIndex, OpenFailsOnMissingDirectory) {
    ir::DiskIndexReader reader;
    EXPECT_FALSE(reader.open("/nonexistent/path/for/ir/index"));
}

TEST(DiskIndex, EmptyDocumentIsAllowed) {
    TempIndex temp("ir_disk_index_empty_doc");
    build(temp.path(), ir::PostingsStorage::Uncompressed, {{"Пустой", ""}});
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    EXPECT_EQ(reader.stats().doc_count, 1u);
    EXPECT_EQ(reader.vocabulary().size(), 0u);
}

TEST(DiskIndex, TotalStreamSizeMatchesFiles) {
    TempIndex temp("ir_disk_index_total");
    const BuildResult built =
        build(temp.path(), ir::PostingsStorage::Uncompressed, {{"Док", "слово другое"}});
    EXPECT_EQ(built.stats.postings_size, temp.file_size("postings.bin"));
    EXPECT_EQ(built.stats.terms_size, temp.file_size("terms.bin"));
    EXPECT_GE(built.stats.total_size, built.stats.postings_size + built.stats.terms_size);
}

TEST(DiskIndex, ManyDocumentsKeepIndexConsistent) {
    TempIndex temp("ir_disk_index_many");
    std::vector<std::pair<std::string, std::string>> documents;
    for (int i = 0; i < 500; ++i) {
        documents.emplace_back("Док " + std::to_string(i),
                               "терм" + std::to_string(i % 50) + " общий");
    }
    build(temp.path(), ir::PostingsStorage::VByte, documents);
    ir::DiskIndexReader reader;
    ASSERT_TRUE(reader.open(temp.path()));
    EXPECT_EQ(reader.stats().doc_count, 500u);


    const std::vector<ir::Posting> common = reader.postings(ir::StringView("общий"));
    ASSERT_EQ(common.size(), 500u);
    for (std::size_t i = 0; i < common.size(); ++i) {
        EXPECT_EQ(common[i].document, i);
        EXPECT_EQ(common[i].frequency, 1u);
    }
}
