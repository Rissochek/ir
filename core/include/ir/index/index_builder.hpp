#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"
#include "ir/index/disk_index.hpp"
#include "ir/text/tokenizer.hpp"

namespace ir {

struct BuildOptions {
    PostingsStorage storage = PostingsStorage::Uncompressed;

    std::size_t segment_bytes = 256u << 20;

    std::size_t max_terms_in_memory = 4'000'000;
};

struct BuildStats {
    std::uint32_t documents = 0;
    std::uint64_t total_tokens = 0;
    std::uint64_t distinct_terms = 0;
    std::uint64_t posting_pairs = 0;
    std::uint64_t segments_flushed = 0;
    DiskIndexStats disk;
};

class IndexBuilder {
public:
    IndexBuilder() = default;
    IndexBuilder(const IndexBuilder&) = delete;
    IndexBuilder& operator=(const IndexBuilder&) = delete;
    ~IndexBuilder();

    bool open(const char* work_directory, BuildOptions options);
    bool add_document(std::uint32_t document_id, StringView title, StringView url,
                      StringView source, const Vector<Token>& tokens);
    bool finish(const char* output_directory, BuildStats* stats);

private:

    struct SegmentPosting {
        StringView term;
        std::uint32_t document = 0;
        std::uint32_t frequency = 0;
    };

    bool flush_segment();
    bool merge_segments(const char* output_directory);
    bool write_dictionary(std::FILE* terms_file, std::FILE* postings_file, BuildStats& stats);

    BuildOptions options_;
    std::string work_directory_;
    std::string forward_path_;
    std::vector<std::string> segment_paths_;
    std::FILE* forward_ = nullptr;

    struct PendingTerm {
        Vector<Posting> postings;
    };
    StringMap<PendingTerm> terms_;
    TermArena arena_;
    std::size_t pending_bytes_ = 0;
    std::uint32_t last_document_ = 0;
    std::uint64_t total_tokens_ = 0;
    std::uint32_t document_count_ = 0;
    std::uint64_t posting_pairs_ = 0;
    bool opened_ = false;
};

}
