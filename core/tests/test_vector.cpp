#include <gtest/gtest.h>

#include <string>

#include "ir/ds/vector.hpp"

namespace {

struct Tracked {
    static int alive;
    int value = 0;

    Tracked() { ++alive; }
    explicit Tracked(int v) : value(v) { ++alive; }
    Tracked(const Tracked& other) : value(other.value) { ++alive; }
    Tracked(Tracked&& other) noexcept : value(other.value) {
        other.value = -1;
        ++alive;
    }
    Tracked& operator=(const Tracked&) = default;
    Tracked& operator=(Tracked&&) = default;
    ~Tracked() { --alive; }
};

int Tracked::alive = 0;

}

TEST(Vector, StartsEmpty) {
    ir::Vector<int> v;
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.size(), 0u);
    EXPECT_EQ(v.capacity(), 0u);
    EXPECT_EQ(v.begin(), v.end());
}

TEST(Vector, GrowsAndPreservesOrder) {
    ir::Vector<int> v;
    for (int i = 0; i < 1000; ++i) {
        v.push_back(i);
    }
    ASSERT_EQ(v.size(), 1000u);
    EXPECT_GE(v.capacity(), 1000u);
    for (int i = 0; i < 1000; ++i) {
        EXPECT_EQ(v[static_cast<std::size_t>(i)], i);
    }
}

TEST(Vector, ReserveDoesNotChangeSize) {
    ir::Vector<int> v;
    v.reserve(64);
    EXPECT_EQ(v.size(), 0u);
    EXPECT_EQ(v.capacity(), 64u);
    v.push_back(7);
    EXPECT_EQ(v.size(), 1u);
    EXPECT_EQ(v.capacity(), 64u);
    EXPECT_EQ(v[0], 7);
}

TEST(Vector, PopBackDestroysLastElement) {
    ir::Vector<Tracked> v;
    v.emplace_back(1);
    v.emplace_back(2);
    ASSERT_EQ(Tracked::alive, 2);
    v.pop_back();
    EXPECT_EQ(Tracked::alive, 1);
    EXPECT_EQ(v.size(), 1u);
    EXPECT_EQ(v.back().value, 1);
}

TEST(Vector, ReallocationKeepsElementsAlive) {
    {
        ir::Vector<Tracked> v;
        for (int i = 0; i < 50; ++i) {
            v.emplace_back(i);
        }
        EXPECT_EQ(Tracked::alive, 50);
        EXPECT_EQ(v[49].value, 49);
    }
    EXPECT_EQ(Tracked::alive, 0);
}

TEST(Vector, CopyIsDeep) {
    ir::Vector<int> original;
    original.push_back(1);
    original.push_back(2);

    ir::Vector<int> copy(original);
    copy[0] = 99;

    EXPECT_EQ(original[0], 1);
    EXPECT_EQ(copy[0], 99);
    EXPECT_EQ(copy.size(), 2u);
}

TEST(Vector, MoveLeavesSourceEmpty) {
    ir::Vector<int> source;
    source.push_back(5);
    ir::Vector<int> moved(std::move(source));

    EXPECT_EQ(moved.size(), 1u);
    EXPECT_EQ(moved[0], 5);
    EXPECT_TRUE(source.empty());
    EXPECT_EQ(source.data(), nullptr);
}

TEST(Vector, ResizeDownDestroys) {
    ir::Vector<Tracked> v;
    for (int i = 0; i < 10; ++i) {
        v.emplace_back(i);
    }
    v.resize(3);
    EXPECT_EQ(v.size(), 3u);
    EXPECT_EQ(Tracked::alive, 3);
}

TEST(Vector, ClearKeepsCapacity) {
    ir::Vector<int> v;
    for (int i = 0; i < 100; ++i) {
        v.push_back(i);
    }
    const std::size_t capacity = v.capacity();
    v.clear();
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.capacity(), capacity);
}

TEST(Vector, ShrinkToFitReducesCapacity) {
    ir::Vector<int> v;
    v.reserve(1024);
    v.push_back(1);
    v.shrink_to_fit();
    EXPECT_EQ(v.capacity(), 1u);
    EXPECT_EQ(v[0], 1);
}

TEST(Vector, ElementSizeAssumption) {

    static_assert(sizeof(ir::Vector<int>) <= 32, "Vector должен оставаться компактным");
    SUCCEED();
}
