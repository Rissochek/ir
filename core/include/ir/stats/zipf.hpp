#pragma once

#include <cstddef>
#include <cstdint>

#include "ir/ds/string_map.hpp"
#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"

namespace ir {

struct TermFrequency {
    std::uint64_t frequency = 0;
    StringView term;
};


class FrequencyTable {
public:
    FrequencyTable() = default;
    FrequencyTable(const FrequencyTable&) = delete;
    FrequencyTable& operator=(const FrequencyTable&) = delete;

    void add(StringView term, std::uint64_t count = 1);
    void add_document(const class Vector<struct Token>& tokens);

    [[nodiscard]] std::size_t size() const noexcept { return counts_.size(); }
    [[nodiscard]] std::uint64_t total_tokens() const noexcept { return total_; }
    [[nodiscard]] std::uint64_t distinct_terms() const noexcept { return counts_.size(); }


    [[nodiscard]] Vector<TermFrequency> ranked() const;

    [[nodiscard]] const StringMap<std::uint64_t>& counts() const noexcept { return counts_; }

private:
    struct ArenaBlock {
        ArenaBlock* next = nullptr;
        std::size_t used = 0;
        std::size_t capacity = 0;
    };

    StringView store(StringView text);

    StringMap<std::uint64_t> counts_;
    ArenaBlock* arena_ = nullptr;
    std::size_t arena_bytes_ = 0;
    std::uint64_t total_ = 0;

public:
    ~FrequencyTable();
};


struct ZipfFit {
    double slope = 0.0;
    double intercept = 0.0;
    std::size_t points = 0;
};

ZipfFit fit_zipf(const Vector<TermFrequency>& ranked, std::size_t rank_from,
                 std::size_t rank_to);


double coverage(const Vector<TermFrequency>& ranked, std::size_t top_n, std::uint64_t total);

}
