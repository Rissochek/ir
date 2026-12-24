#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>

#include "ir/ds/hash.hpp"
#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"

namespace ir {

template <typename V>
class StringMap {
public:
    struct Entry {
        StringView key;
        V value;
        std::uint64_t hash = 0;
        bool occupied = false;
    };

    StringMap() = default;
    explicit StringMap(std::size_t expected) { reserve(expected); }
    StringMap(StringMap&&) noexcept = default;
    StringMap& operator=(StringMap&&) noexcept = default;

    void reserve(std::size_t expected) {


        std::size_t capacity = 16;
        while (capacity * 7 / 10 < expected) {
            capacity *= 2;
        }
        if (capacity <= capacity_) {
            return;
        }
        rehash(capacity);
    }


    V* find(StringView key) noexcept {
        if (size_ == 0) {
            return nullptr;
        }
        const std::uint64_t hash = hash_bytes(key);
        std::size_t slot = static_cast<std::size_t>(hash) & mask_;
        while (true) {
            Entry& entry = slots_[slot];
            if (!entry.occupied) {
                return nullptr;
            }
            if (entry.hash == hash && entry.key == key) {
                return &entry.value;
            }
            slot = (slot + 1) & mask_;
        }
    }

    const V* find(StringView key) const noexcept {
        return const_cast<StringMap*>(this)->find(key);
    }

    bool contains(StringView key) const noexcept { return find(key) != nullptr; }


    bool insert(StringView key, const V& value) { return insert_impl(key, value); }

    bool insert(StringView key, V&& value) { return insert_impl(key, std::move(value)); }


    V& operator[](StringView key) {
        maybe_grow();
        const std::uint64_t hash = hash_bytes(key);
        std::size_t slot = static_cast<std::size_t>(hash) & mask_;
        while (true) {
            Entry& entry = slots_[slot];
            if (!entry.occupied) {
                entry.key = key;
                entry.value = V();
                entry.hash = hash;
                entry.occupied = true;
                ++size_;
                return entry.value;
            }
            if (entry.hash == hash && entry.key == key) {
                return entry.value;
            }
            slot = (slot + 1) & mask_;
        }
    }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    template <typename Fn>
    void for_each(Fn&& fn) const {
        for (const Entry& entry : slots_) {
            if (entry.occupied) {
                fn(entry.key, entry.value);
            }
        }
    }

private:
    template <typename VRef>
    bool insert_impl(StringView key, VRef&& value) {
        maybe_grow();
        const std::uint64_t hash = hash_bytes(key);
        std::size_t slot = static_cast<std::size_t>(hash) & mask_;
        while (true) {
            Entry& entry = slots_[slot];
            if (!entry.occupied) {
                entry.key = key;
                entry.value = std::forward<VRef>(value);
                entry.hash = hash;
                entry.occupied = true;
                ++size_;
                return true;
            }
            if (entry.hash == hash && entry.key == key) {
                entry.value = std::forward<VRef>(value);
                return false;
            }
            slot = (slot + 1) & mask_;
        }
    }

    void maybe_grow() {
        if (capacity_ == 0) {
            rehash(16);
            return;
        }
        if ((size_ + 1) * 10 > capacity_ * 7) {
            rehash(capacity_ * 2);
        }
    }

    void rehash(std::size_t capacity) {
        Vector<Entry> fresh;
        fresh.resize(capacity);
        for (Entry& entry : fresh) {
            entry.occupied = false;
        }
        const std::size_t mask = capacity - 1;
        for (Entry& entry : slots_) {
            if (!entry.occupied) {
                continue;
            }
            std::size_t slot = static_cast<std::size_t>(entry.hash) & mask;
            while (fresh[slot].occupied) {
                slot = (slot + 1) & mask;
            }
            fresh[slot] = entry;
        }
        slots_ = std::move(fresh);
        capacity_ = capacity;
        mask_ = mask;
    }

    Vector<Entry> slots_;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
    std::size_t mask_ = 0;
};

}
