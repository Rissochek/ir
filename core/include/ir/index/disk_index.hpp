#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"
#include "ir/index/in_memory_index.hpp"

namespace ir {

enum class PostingsStorage : std::uint8_t {
    Uncompressed = 0,
    VByte = 1,
};

struct DiskIndexOptions {
    PostingsStorage storage = PostingsStorage::Uncompressed;
};

struct DiskIndexStats {
    std::uint64_t terms_size = 0;
    std::uint64_t postings_size = 0;
    std::uint64_t docs_size = 0;
    std::uint64_t total_size = 0;
    std::uint64_t norms_size = 0;
    std::uint32_t term_count = 0;
    std::uint32_t doc_count = 0;
    std::uint64_t posting_count = 0;
    std::uint64_t total_tokens = 0;

    double average_term_bytes = 0.0;
    double average_term_chars = 0.0;
};

struct ForwardRecord {
    std::uint32_t id = 0;
    std::string title;
    std::string url;
    std::string source;
    std::uint32_t token_count = 0;
    std::uint32_t unique_terms = 0;
};


class DiskIndexWriter {
public:
    DiskIndexWriter() = default;
    DiskIndexWriter(const DiskIndexWriter&) = delete;
    DiskIndexWriter& operator=(const DiskIndexWriter&) = delete;
    ~DiskIndexWriter();

    bool open(const char* directory, DiskIndexOptions options);
    bool add_document(const ForwardRecord& document, const Vector<Token>& tokens);


    bool finish(DiskIndexStats* stats);

private:
    struct PendingTerm {
        Vector<Posting> postings;
        std::uint32_t text_length = 0;
    };

    bool write_header(std::uint64_t terms_size, std::uint64_t postings_size, std::uint64_t docs_size,
                      std::uint64_t total_tokens);

    DiskIndexOptions options_;
    std::FILE* file_meta_ = nullptr;
    std::FILE* file_terms_ = nullptr;
    std::FILE* file_postings_ = nullptr;
    std::FILE* file_docs_ = nullptr;
    std::string directory_;

    StringMap<PendingTerm> terms_;
    TermArena arena_;
    std::uint64_t posting_count_ = 0;
    std::uint64_t total_tokens_ = 0;
    std::uint32_t doc_count_ = 0;
    std::uint32_t term_count_for_header_ = 0;
    bool opened_ = false;
};


class DiskIndexReader {
public:
    DiskIndexReader() = default;
    DiskIndexReader(const DiskIndexReader&) = delete;
    DiskIndexReader& operator=(const DiskIndexReader&) = delete;
    ~DiskIndexReader();

    bool open(const char* directory);

    [[nodiscard]] std::vector<Posting> postings(StringView term) const;
    [[nodiscard]] const ForwardRecord* document(std::uint32_t id) const;
    [[nodiscard]] const DiskIndexStats& stats() const noexcept { return stats_; }
    [[nodiscard]] std::size_t vocabulary_size() const noexcept { return vocabulary_.size(); }


    [[nodiscard]] const Vector<StringView>& vocabulary() const noexcept { return vocabulary_; }


    [[nodiscard]] const std::vector<std::uint32_t>& document_ids() const noexcept {
        return doc_ids_;
    }


    bool term_stats(StringView term, std::uint32_t* df, std::uint32_t* cf) const;


    [[nodiscard]] double document_norm(std::uint32_t id) const;
    [[nodiscard]] bool has_norms() const noexcept { return !norms_by_id_.empty(); }

private:
    struct TermRef {
        std::uint64_t posting_offset = 0;
        std::uint32_t df = 0;
        std::uint32_t cf = 0;
    };

    mutable std::FILE* postings_ = nullptr;
    TermArena arena_;
    StringMap<TermRef> dictionary_;
    Vector<StringView> vocabulary_;
    std::vector<ForwardRecord> documents_;
    std::vector<std::uint32_t> doc_ids_;
    std::unordered_map<std::uint32_t, std::size_t> doc_by_id_;

    std::unordered_map<std::uint32_t, double> norms_by_id_;
    DiskIndexStats stats_;
    bool compressed_ = false;
};

}
