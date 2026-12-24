#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ir/corpus/wiki_dump.hpp"

namespace {

struct PageSink {
    std::vector<std::uint32_t> ids;
    std::vector<std::uint32_t> namespaces;
    std::vector<std::string> titles;

    void operator()(const ir::PageRecord& record) {
        ids.push_back(record.id);
        namespaces.push_back(record.namespace_id);
        titles.emplace_back(record.title.data(), record.title.size());
    }
};

}

TEST(WikiDump, ParsesSinglePageRow) {
    const std::string dump =
        "INSERT INTO `page` VALUES (10,0,'Астрономия',1,0,'20200101',NULL,0);\n";
    PageSink sink;
    const std::uint64_t count = ir::parse_page_dump(dump.data(), dump.size(), std::ref(sink));
    EXPECT_EQ(count, 1u);
    ASSERT_EQ(sink.ids.size(), 1u);
    EXPECT_EQ(sink.ids[0], 10u);
    EXPECT_EQ(sink.namespaces[0], 0u);
    EXPECT_EQ(sink.titles[0], "Астрономия");
}

TEST(WikiDump, ParsesMultipleRows) {
    const std::string dump =
        "INSERT INTO `page` VALUES (10,0,'Астрономия',1,0),(11,0,'Звезда',1,0),(12,14,'Астрономия',1,0);";
    PageSink sink;
    const std::uint64_t count = ir::parse_page_dump(dump.data(), dump.size(), std::ref(sink));
    EXPECT_EQ(count, 3u);
    EXPECT_EQ(sink.ids[2], 12u);
    EXPECT_EQ(sink.namespaces[2], 14u);
}

TEST(WikiDump, HandlesEscapedQuotes) {


    const std::string dump = "INSERT INTO `page` VALUES (5,0,'Об\\'ект',1,0);";
    PageSink sink;
    ir::parse_page_dump(dump.data(), dump.size(), std::ref(sink));
    ASSERT_EQ(sink.ids.size(), 1u);
    EXPECT_EQ(sink.ids[0], 5u);

    EXPECT_NE(sink.titles[0].find("ект"), std::string::npos);
}

TEST(WikiDump, HandlesDoubledQuotes) {
    const std::string dump = "INSERT INTO `page` VALUES (6,0,'Д''Артаньян',1,0);";
    PageSink sink;
    ir::parse_page_dump(dump.data(), dump.size(), std::ref(sink));
    ASSERT_EQ(sink.titles.size(), 1u);
    EXPECT_EQ(sink.titles[0], "Д''Артаньян");
}

TEST(WikiDump, SkipsRowsWithoutLeadingDigit) {
    const std::string dump = "INSERT INTO `page` VALUES (7,0,'Нормально',1,0),('x','y');";
    PageSink sink;
    ir::parse_page_dump(dump.data(), dump.size(), std::ref(sink));
    EXPECT_EQ(sink.ids.size(), 1u);
    EXPECT_EQ(sink.ids[0], 7u);
}

TEST(WikiDump, EmptyInput) {
    PageSink sink;
    EXPECT_EQ(ir::parse_page_dump("", 0, std::ref(sink)), 0u);
    EXPECT_TRUE(sink.ids.empty());
}

TEST(WikiDump, ParsesCategoryLinks) {
    const std::string dump =
        "INSERT INTO `categorylinks` VALUES (10,'Астрономия','page','','',NULL,0),"
        "(11,'Звёзды','page','','',NULL,0);";
    std::vector<std::uint32_t> ids;
    std::vector<std::string> cats;
    const std::uint64_t count = ir::parse_categorylinks_dump(
        dump.data(), dump.size(), [&](const ir::CategoryLink& link) {
            ids.push_back(link.page_id);
            cats.emplace_back(link.category.data(), link.category.size());
        });
    EXPECT_EQ(count, 2u);
    ASSERT_EQ(ids.size(), 2u);
    EXPECT_EQ(ids[0], 10u);
    EXPECT_EQ(cats[0], "Астрономия");
    EXPECT_EQ(cats[1], "Звёзды");
}

TEST(WikiDump, NormalizesCategoryTitle) {
    char scratch[256];
    const ir::StringView result =
        ir::normalize_category_title(ir::StringView("Категория:Астрономия"), scratch, sizeof(scratch));
    EXPECT_EQ(result, ir::StringView("Астрономия"));
}

TEST(WikiDump, NormalizeReplacesSpacesWithUnderscores) {
    char scratch[256];
    const ir::StringView result = ir::normalize_category_title(
        ir::StringView("Категория:История науки"), scratch, sizeof(scratch));
    EXPECT_EQ(result, ir::StringView("История_науки"));
}

TEST(WikiDump, NormalizeHandlesNonBreakingSpace) {
    char scratch[256];

    const ir::StringView result =
        ir::normalize_category_title(ir::StringView("Звёзды\xC2\xA0гиганты"), scratch, sizeof(scratch));
    EXPECT_EQ(result, ir::StringView("Звёзды_гиганты"));
}

TEST(WikiDump, NormalizeLeavesPlainTitle) {
    char scratch[256];
    const ir::StringView result =
        ir::normalize_category_title(ir::StringView("Астрономия"), scratch, sizeof(scratch));
    EXPECT_EQ(result, ir::StringView("Астрономия"));
}
