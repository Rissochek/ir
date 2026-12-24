#include "ir/index/in_memory_index.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <new>

namespace ir {

TermArena::~TermArena() { release(); }

void TermArena::release() noexcept {
    Block* block = head_;
    while (block != nullptr) {
        Block* next = block->next;
        ::operator delete(block);
        block = next;
    }
    head_ = nullptr;
    bytes_used_ = 0;
}

TermArena::Block* TermArena::allocate_block(std::size_t minimum) {
    std::size_t capacity = kBlockSize;
    if (minimum > capacity) {
        capacity = minimum;
    }

    void* raw = ::operator new(sizeof(Block) + capacity);
    auto* block = new (raw) Block();
    block->capacity = capacity;
    block->next = head_;
    head_ = block;
    bytes_used_ += capacity;
    return block;
}

StringView TermArena::store(StringView text) {
    if (text.empty()) {
        return StringView();
    }

    if (head_ == nullptr || head_->capacity - head_->used < text.size()) {
        allocate_block(text.size());
    }
    char* base = reinterpret_cast<char*>(head_ + 1);
    char* slot = base + head_->used;
    std::memcpy(slot, text.data(), text.size());
    head_->used += text.size();
    return StringView(slot, text.size());
}

void InMemoryIndex::add_document(std::uint32_t document_id, const Vector<Token>& tokens) {


    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const StringView term = tokens[i].text;
        if (term.empty()) {
            continue;
        }


        TermEntry* existing = terms_.find(term);
        if (existing != nullptr) {
            if (existing->postings.empty() || existing->postings.back().document != document_id) {
                Posting posting;
                posting.document = document_id;
                posting.frequency = 1;
                existing->postings.push_back(posting);
                ++posting_count_;
            } else {
                ++existing->postings.back().frequency;
            }
            continue;
        }
        const StringView stored = arena_.store(term);
        TermEntry entry;
        entry.text_length = static_cast<std::uint32_t>(stored.size());
        Posting posting;
        posting.document = document_id;
        posting.frequency = 1;
        entry.postings.push_back(posting);
        terms_.insert(stored, std::move(entry));
        ++posting_count_;
    }
}

}
