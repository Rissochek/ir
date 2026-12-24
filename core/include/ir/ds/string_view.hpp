#pragma once

#include <cstddef>
#include <cstring>

namespace ir {

class StringView {
public:
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    constexpr StringView() noexcept = default;
    constexpr StringView(const char* data, std::size_t size) noexcept : data_(data), size_(size) {}

    StringView(const char* cstr) noexcept
        : data_(cstr), size_(cstr == nullptr ? 0 : std::strlen(cstr)) {}

    [[nodiscard]] const char* data() const noexcept { return data_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    [[nodiscard]] const char* begin() const noexcept { return data_; }
    [[nodiscard]] const char* end() const noexcept { return data_ + size_; }

    char operator[](std::size_t index) const noexcept { return data_[index]; }

    [[nodiscard]] StringView substr(std::size_t offset, std::size_t count = npos) const noexcept {
        if (offset > size_) {
            return StringView();
        }
        const std::size_t available = size_ - offset;
        return StringView(data_ + offset, count < available ? count : available);
    }

    [[nodiscard]] std::size_t find(char needle) const noexcept {
        for (std::size_t i = 0; i < size_; ++i) {
            if (data_[i] == needle) {
                return i;
            }
        }
        return npos;
    }

    [[nodiscard]] std::size_t find(StringView needle) const noexcept {
        if (needle.size_ > size_) {
            return npos;
        }
        for (std::size_t i = 0; i + needle.size_ <= size_; ++i) {
            if (std::memcmp(data_ + i, needle.data_, needle.size_) == 0) {
                return i;
            }
        }
        return npos;
    }

    [[nodiscard]] bool starts_with(StringView prefix) const noexcept {
        return prefix.size_ <= size_ && std::memcmp(data_, prefix.data_, prefix.size_) == 0;
    }

    [[nodiscard]] bool ends_with(StringView suffix) const noexcept {
        return suffix.size_ <= size_ &&
               std::memcmp(data_ + size_ - suffix.size_, suffix.data_, suffix.size_) == 0;
    }

    [[nodiscard]] int compare(StringView other) const noexcept {
        const std::size_t common = size_ < other.size_ ? size_ : other.size_;
        const int result = common == 0 ? 0 : std::memcmp(data_, other.data_, common);
        if (result != 0) {
            return result;
        }
        if (size_ == other.size_) {
            return 0;
        }
        return size_ < other.size_ ? -1 : 1;
    }

    friend bool operator==(StringView a, StringView b) noexcept {
        return a.size_ == b.size_ &&
               (a.size_ == 0 || std::memcmp(a.data_, b.data_, a.size_) == 0);
    }

    friend bool operator!=(StringView a, StringView b) noexcept { return !(a == b); }
    friend bool operator<(StringView a, StringView b) noexcept { return a.compare(b) < 0; }

private:
    const char* data_ = nullptr;
    std::size_t size_ = 0;
};

}
