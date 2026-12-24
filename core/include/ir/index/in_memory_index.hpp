#pragma once

#include <cstddef>
#include <cstdint>

#include "ir/ds/string_map.hpp"
#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"
#include "ir/text/tokenizer.hpp"

namespace ir {


struct Posting {
    std::uint32_t document = 0;
    std::uint32_t frequency = 0;
};

struct TermEntry {
    Vector<Posting> postings;

    std::uint32_t text_length = 0;
};


class TermArena {
public:
    TermArena() = default;
    TermArena(const TermArena&) = delete;
    TermArena& operator=(const TermArena&) = delete;

    TermArena(TermArena&& other) noexcept : head_(other.head_), bytes_used_(other.bytes_used_) {
        other.head_ = nullptr;
        other.bytes_used_ = 0;
    }
    TermArena& operator=(TermArena&& other) noexcept {
        if (this != &other) {
            release();
            head_ = other.head_;
            bytes_used_ = other.bytes_used_;
            other.head_ = nullptr;
            other.bytes_used_ = 0;
        }
        return *this;
    }
    ~TermArena();


    StringView store(StringView text);

    [[nodiscard]] std::size_t bytes_used() const noexcept { return bytes_used_; }

private:
    struct Block {
        Block* next = nullptr;
        std::size_t used = 0;
        std::size_t capacity = 0;
    };

    static constexpr std::size_t kBlockSize = 1u << 20;

    Block* allocate_block(std::size_t minimum);
    void release() noexcept;

    Block* head_ = nullptr;
    std::size_t bytes_used_ = 0;
};

class InMemoryIndex {
public:
    InMemoryIndex() = default;
    InMemoryIndex(const InMemoryIndex&) = delete;
    InMemoryIndex& operator=(const InMemoryIndex&) = delete;

    void add_document(std::uint32_t document_id, const Vector<Token>& tokens);

    [[nodiscard]] std::size_t term_count() const noexcept { return terms_.size(); }
    [[nodiscard]] std::size_t posting_count() const noexcept { return posting_count_; }
    [[nodiscard]] std::size_t term_bytes() const noexcept { return arena_.bytes_used(); }
    [[nodiscard]] const StringMap<TermEntry>& terms() const noexcept { return terms_; }

private:
    StringMap<TermEntry> terms_;
    TermArena arena_;
    std::size_t posting_count_ = 0;
};


bool ensure_directory(const char* path) noexcept;

}
