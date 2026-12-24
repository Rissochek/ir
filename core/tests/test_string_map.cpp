#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "ir/ds/string_map.hpp"

namespace {


ir::StringView sv(const std::string& text) {
    return ir::StringView(text.data(), text.size());
}

}

TEST(StringMap, EmptyMapFindsNothing) {
    ir::StringMap<int> map;
    EXPECT_EQ(map.size(), 0u);
    EXPECT_EQ(map.find(ir::StringView("нет")), nullptr);
}

TEST(StringMap, InsertAndFind) {
    ir::StringMap<int> map;
    const std::string key = "терм";
    EXPECT_TRUE(map.insert(sv(key), 42));
    ASSERT_NE(map.find(sv(key)), nullptr);
    EXPECT_EQ(*map.find(sv(key)), 42);
    EXPECT_EQ(map.size(), 1u);
}

TEST(StringMap, InsertSameKeyUpdatesValue) {
    ir::StringMap<int> map;
    const std::string key = "терм";
    EXPECT_TRUE(map.insert(sv(key), 1));
    EXPECT_FALSE(map.insert(sv(key), 2));
    EXPECT_EQ(map.size(), 1u);
    EXPECT_EQ(*map.find(sv(key)), 2);
}

TEST(StringMap, SubscriptCreatesDefault) {
    ir::StringMap<int> map;
    const std::string key = "новый";
    map[sv(key)] = 7;
    EXPECT_EQ(map.size(), 1u);
    EXPECT_EQ(*map.find(sv(key)), 7);
}

TEST(StringMap, SubscriptKeepsExistingValue) {
    ir::StringMap<int> map;
    const std::string key = "есть";
    map[sv(key)] = 5;
    const int value = map[sv(key)];
    EXPECT_EQ(value, 5);
    EXPECT_EQ(map.size(), 1u);
}

TEST(StringMap, ManyKeysDoNotCollideInResults) {


    ir::StringMap<int> map;
    std::vector<std::unique_ptr<std::string>> keys;
    keys.reserve(5000);
    for (int i = 0; i < 5000; ++i) {
        keys.push_back(std::make_unique<std::string>("term_" + std::to_string(i)));
        map.insert(sv(*keys.back()), i);
    }
    EXPECT_EQ(map.size(), 5000u);
    for (int i = 0; i < 5000; ++i) {
        const int* value = map.find(sv(*keys[static_cast<std::size_t>(i)]));
        ASSERT_NE(value, nullptr) << "потерян ключ " << i;
        EXPECT_EQ(*value, i);
    }
}

TEST(StringMap, PrefixKeysAreDistinct) {
    ir::StringMap<int> map;
    const std::string a = "поиск";
    const std::string b = "поисковый";
    map.insert(sv(a), 1);
    map.insert(sv(b), 2);
    EXPECT_EQ(*map.find(sv(a)), 1);
    EXPECT_EQ(*map.find(sv(b)), 2);
}

TEST(StringMap, ForEachVisitsEveryEntry) {
    ir::StringMap<int> map;
    std::vector<std::string> keys = {"a1", "b2", "c3", "d4"};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        map.insert(sv(keys[i]), static_cast<int>(i));
    }
    std::size_t visited = 0;
    int sum = 0;
    map.for_each([&](ir::StringView, const int& value) {
        ++visited;
        sum += value;
    });
    EXPECT_EQ(visited, keys.size());
    EXPECT_EQ(sum, 0 + 1 + 2 + 3);
}

TEST(StringMap, EmptyKeyIsSupported) {
    ir::StringMap<int> map;
    map.insert(ir::StringView(""), 1);
    ASSERT_NE(map.find(ir::StringView("")), nullptr);
    EXPECT_EQ(*map.find(ir::StringView("")), 1);
}

TEST(StringMap, ReserveKeepsEfficiency) {
    ir::StringMap<int> map(100'000);
    EXPECT_EQ(map.size(), 0u);
    std::vector<std::unique_ptr<std::string>> keys;
    for (int i = 0; i < 1000; ++i) {
        keys.push_back(std::make_unique<std::string>("term_" + std::to_string(i)));
        map.insert(sv(*keys.back()), i);
    }
    EXPECT_EQ(map.size(), 1000u);
    EXPECT_EQ(*map.find(sv(*keys.back())), 999);
}

TEST(StringMap, HashIsStable) {
    EXPECT_EQ(ir::hash_bytes(ir::StringView("abc")), ir::hash_bytes(ir::StringView("abc")));
    EXPECT_NE(ir::hash_bytes(ir::StringView("abc")), ir::hash_bytes(ir::StringView("abd")));
}
