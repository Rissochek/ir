#pragma once

#include <cstddef>
#include <new>
#include <utility>

namespace ir {

template <typename T>
class Vector {
public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    Vector() noexcept = default;
    explicit Vector(std::size_t capacity) { reserve(capacity); }

    Vector(const Vector& other) { copy_from(other); }

    Vector& operator=(const Vector& other) {
        if (this != &other) {
            clear();
            copy_from(other);
        }
        return *this;
    }

    Vector(Vector&& other) noexcept
        : data_(other.data_), size_(other.size_), capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    Vector& operator=(Vector&& other) noexcept {
        if (this != &other) {
            destroy_all();
            ::operator delete(data_);
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = nullptr;
            other.size_ = 0;
            other.capacity_ = 0;
        }
        return *this;
    }

    ~Vector() {
        destroy_all();
        ::operator delete(data_);
    }

    void push_back(const T& value) { emplace_back(value); }
    void push_back(T&& value) { emplace_back(std::move(value)); }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        if (size_ == capacity_) {
            grow(capacity_ == 0 ? std::size_t{4} : capacity_ * 2);
        }
        T* slot = new (data_ + size_) T(std::forward<Args>(args)...);
        ++size_;
        return *slot;
    }

    void pop_back() {
        --size_;
        data_[size_].~T();
    }

    void clear() {
        destroy_all();
        size_ = 0;
    }

    void reserve(std::size_t capacity) {
        if (capacity > capacity_) {
            grow(capacity);
        }
    }

    void resize(std::size_t size) {
        if (size < size_) {
            for (std::size_t i = size; i < size_; ++i) {
                data_[i].~T();
            }
            size_ = size;
            return;
        }
        if (size > capacity_) {
            grow(size);
        }
        for (std::size_t i = size_; i < size; ++i) {
            new (data_ + i) T();
        }
        size_ = size;
    }

    void shrink_to_fit() {
        if (size_ == capacity_) {
            return;
        }
        if (size_ == 0) {
            ::operator delete(data_);
            data_ = nullptr;
            capacity_ = 0;
            return;
        }
        grow(size_);
    }

    [[nodiscard]] T* data() noexcept { return data_; }
    [[nodiscard]] const T* data() const noexcept { return data_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    T& operator[](std::size_t index) noexcept { return data_[index]; }
    const T& operator[](std::size_t index) const noexcept { return data_[index]; }

    T& front() noexcept { return data_[0]; }
    const T& front() const noexcept { return data_[0]; }
    T& back() noexcept { return data_[size_ - 1]; }
    const T& back() const noexcept { return data_[size_ - 1]; }

    iterator begin() noexcept { return data_; }
    iterator end() noexcept { return data_ + size_; }
    const_iterator begin() const noexcept { return data_; }
    const_iterator end() const noexcept { return data_ + size_; }

private:
    void copy_from(const Vector& other) {
        if (other.size_ == 0) {
            return;
        }
        data_ = static_cast<T*>(::operator new(other.size_ * sizeof(T)));
        capacity_ = other.size_;
        for (std::size_t i = 0; i < other.size_; ++i) {
            new (data_ + i) T(other.data_[i]);
        }
        size_ = other.size_;
    }

    void grow(std::size_t capacity) {
        T* fresh = capacity == 0 ? nullptr : static_cast<T*>(::operator new(capacity * sizeof(T)));
        for (std::size_t i = 0; i < size_; ++i) {
            new (fresh + i) T(std::move(data_[i]));
            data_[i].~T();
        }
        ::operator delete(data_);
        data_ = fresh;
        capacity_ = capacity;
    }

    void destroy_all() {
        for (std::size_t i = 0; i < size_; ++i) {
            data_[i].~T();
        }
    }

    T* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
};

}
