#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "ir/index/disk_index.hpp"
#include "ir/search/weighting.hpp"
#include "ir/text/tokenizer.hpp"

namespace ir {

struct RankedHit {
    std::uint32_t document = 0;
    double score = 0.0;
    std::string title;
    std::string url;
};

struct RankedResult {
    std::vector<RankedHit> hits;
    std::uint64_t candidates = 0;
    double seconds = 0.0;
    std::string error;
    bool ok = false;
    std::uint64_t postings_read = 0;
};

class TfIdfRanker {
public:
    TfIdfRanker(const DiskIndexReader& index, TokenizerOptions options)
        : index_(index), options_(options) {}


    RankedResult search(StringView query_text, std::size_t limit) const;

private:
    const DiskIndexReader& index_;
    TokenizerOptions options_;
};

}
