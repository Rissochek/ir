#include <gtest/gtest.h>

#include "ir/ds/string_view.hpp"

TEST(StringView, ComparesByContent) {
    const char buffer[] = "abcdef";
    const ir::StringView a(buffer, 3);
    const ir::StringView b("abc");
    EXPECT_EQ(a, b);
    EXPECT_FALSE(a != b);
}

TEST(StringView, DifferentLengthsAreNotEqual) {
    EXPECT_NE(ir::StringView("abc"), ir::StringView("abcd"));
}

TEST(StringView, EmptyEqualsEmpty) {
    EXPECT_EQ(ir::StringView(), ir::StringView(""));
}

TEST(StringView, SubstrClampsToSize) {
    const ir::StringView v("abcdef");
    EXPECT_EQ(v.substr(2), ir::StringView("cdef"));
    EXPECT_EQ(v.substr(2, 2), ir::StringView("cd"));
    EXPECT_EQ(v.substr(100).size(), 0u);
    EXPECT_EQ(v.substr(5, 100), ir::StringView("f"));
}

TEST(StringView, FindChar) {
    const ir::StringView v("hello");
    EXPECT_EQ(v.find('l'), 2u);
    EXPECT_EQ(v.find('z'), ir::StringView::npos);
}

TEST(StringView, FindSubstring) {
    const ir::StringView v("московский институт");
    const ir::StringView needle("институт");

    EXPECT_EQ(v.find(needle), 21u);
    EXPECT_EQ(v.substr(21), needle);
    EXPECT_EQ(v.find(ir::StringView("авиа")), ir::StringView::npos);
}

TEST(StringView, PrefixAndSuffix) {
    const ir::StringView v("поисковый");
    EXPECT_TRUE(v.starts_with(ir::StringView("поиск")));
    EXPECT_FALSE(v.starts_with(ir::StringView("иск")));
    EXPECT_TRUE(v.ends_with(ir::StringView("вый")));
    EXPECT_FALSE(v.ends_with(ir::StringView("овы")));
    EXPECT_TRUE(v.ends_with(ir::StringView("")));
}

TEST(StringView, LexicographicOrder) {
    EXPECT_LT(ir::StringView("abc"), ir::StringView("abd"));
    EXPECT_LT(ir::StringView("abc"), ir::StringView("abcd"));
    EXPECT_FALSE(ir::StringView("abd") < ir::StringView("abc"));
}

TEST(StringView, NullCStringIsEmpty) {
    const ir::StringView v{static_cast<const char*>(nullptr)};
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.size(), 0u);
}

TEST(StringView, DoesNotOwnMemory) {
    char buffer[] = "term";
    const ir::StringView v(buffer, 4);
    buffer[0] = 'T';
    EXPECT_EQ(v[0], 'T');
}
