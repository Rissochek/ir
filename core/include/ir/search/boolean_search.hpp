#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ir/index/disk_index.hpp"
#include "ir/search/query_parser.hpp"

namespace ir {

struct SearchHit {
    std::uint32_t document = 0;
    std::string title;
    std::string url;
};

struct SearchResult {
    std::vector<SearchHit> hits;
    std::uint64_t candidates = 0;
    double seconds = 0.0;
    std::string error;
    bool ok = false;

    std::uint64_t postings_read = 0;
};

class BooleanSearcher {
public:
    BooleanSearcher(const DiskIndexReader& index, TokenizerOptions options)
        : index_(index), options_(options) {}


    SearchResult search(StringView query_text, std::size_t limit) const;

private:

    std::vector<std::uint32_t> evaluate(const ParsedQuery& query, std::int32_t node,
                                        std::uint64_t& postings_read) const;


    std::vector<std::uint32_t> evaluate_phrase(const std::string& phrase,
                                               std::uint64_t& postings_read) const;

    const DiskIndexReader& index_;
    TokenizerOptions options_;
};


std::vector<std::uint32_t> intersect_sorted(const std::vector<std::uint32_t>& left,
                                            const std::vector<std::uint32_t>& right);
std::vector<std::uint32_t> union_sorted(const std::vector<std::uint32_t>& left,
                                        const std::vector<std::uint32_t>& right);
std::vector<std::uint32_t> difference_sorted(const std::vector<std::uint32_t>& universe,
                                             const std::vector<std::uint32_t>& excluded);

}
