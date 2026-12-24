#include "ir/stats/zipf.hpp"

#include <cmath>
#include <cstring>
#include <new>

#include "ir/text/tokenizer.hpp"

namespace ir {

FrequencyTable::~FrequencyTable() {
    ArenaBlock* block = arena_;
    while (block != nullptr) {
        ArenaBlock* next = block->next;
        ::operator delete(block);
        block = next;
    }
}

StringView FrequencyTable::store(StringView text) {
    const std::size_t capacity = text.size() > (1u << 20) ? text.size() : (1u << 20);
    if (arena_ == nullptr || arena_->capacity - arena_->used < text.size()) {
        void* raw = ::operator new(sizeof(ArenaBlock) + capacity);
        auto* block = new (raw) ArenaBlock();
        block->capacity = capacity;
        block->next = arena_;
        arena_ = block;
        arena_bytes_ += capacity;
    }
    char* base = reinterpret_cast<char*>(arena_ + 1);
    char* slot = base + arena_->used;
    std::memcpy(slot, text.data(), text.size());
    arena_->used += text.size();
    return StringView(slot, text.size());
}

void FrequencyTable::add(StringView term, std::uint64_t count) {
    if (term.empty()) {
        return;
    }
    std::uint64_t* existing = counts_.find(term);
    if (existing != nullptr) {
        *existing += count;
        total_ += count;
        return;
    }
    const StringView stored = store(term);
    counts_.insert(stored, count);
    total_ += count;
}

void FrequencyTable::add_document(const Vector<Token>& tokens) {
    for (const Token& token : tokens) {
        add(token.text);
    }
}

namespace {


void merge_sort(Vector<TermFrequency>& data, Vector<TermFrequency>& scratch, std::size_t left,
                std::size_t right) {
    if (right - left < 2) {
        return;
    }
    const std::size_t middle = left + (right - left) / 2;
    merge_sort(data, scratch, left, middle);
    merge_sort(data, scratch, middle, right);

    std::size_t i = left;
    std::size_t j = middle;
    std::size_t out = left;
    while (i < middle && j < right) {
        const TermFrequency& a = data[i];
        const TermFrequency& b = data[j];
        const bool take_b = (b.frequency > a.frequency) ||
                            (b.frequency == a.frequency && b.term < a.term);
        if (take_b) {
            scratch[out++] = data[j++];
        } else {
            scratch[out++] = data[i++];
        }
    }
    while (i < middle) {
        scratch[out++] = data[i++];
    }
    while (j < right) {
        scratch[out++] = data[j++];
    }
    for (std::size_t k = left; k < right; ++k) {
        data[k] = scratch[k];
    }
}

}

Vector<TermFrequency> FrequencyTable::ranked() const {
    Vector<TermFrequency> items;
    items.reserve(counts_.size());
    counts_.for_each([&](StringView term, const std::uint64_t& count) {
        TermFrequency item;
        item.term = term;
        item.frequency = count;
        items.push_back(item);
    });
    Vector<TermFrequency> scratch;
    scratch.resize(items.size());
    if (items.size() > 1) {
        merge_sort(items, scratch, 0, items.size());
    }
    return items;
}

ZipfFit fit_zipf(const Vector<TermFrequency>& ranked, std::size_t rank_from,
                 std::size_t rank_to) {
    ZipfFit fit;
    if (ranked.empty() || rank_from == 0) {
        return fit;
    }
    const std::size_t last = rank_to == 0 || rank_to > ranked.size() ? ranked.size() : rank_to;
    if (last <= rank_from || last - rank_from < 2) {
        return fit;
    }

    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_xx = 0.0;
    double sum_xy = 0.0;
    std::size_t points = 0;
    for (std::size_t i = rank_from - 1; i < last; ++i) {
        if (ranked[i].frequency == 0) {
            continue;
        }
        const double x = std::log(static_cast<double>(i + 1));
        const double y = std::log(static_cast<double>(ranked[i].frequency));
        sum_x += x;
        sum_y += y;
        sum_xx += x * x;
        sum_xy += x * y;
        ++points;
    }
    if (points < 2) {
        return fit;
    }
    const double n = static_cast<double>(points);
    const double denominator = n * sum_xx - sum_x * sum_x;
    if (std::fabs(denominator) < 1e-12) {
        return fit;
    }
    fit.slope = (n * sum_xy - sum_x * sum_y) / denominator;
    fit.intercept = (sum_y - fit.slope * sum_x) / n;
    fit.points = points;
    return fit;
}

double coverage(const Vector<TermFrequency>& ranked, std::size_t top_n, std::uint64_t total) {
    if (total == 0 || ranked.empty()) {
        return 0.0;
    }
    const std::size_t limit = top_n < ranked.size() ? top_n : ranked.size();
    std::uint64_t covered = 0;
    for (std::size_t i = 0; i < limit; ++i) {
        covered += ranked[i].frequency;
    }
    return static_cast<double>(covered) / static_cast<double>(total);
}

}
