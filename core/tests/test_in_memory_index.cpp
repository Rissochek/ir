#include <gtest/gtest.h>

#include "ir/index/in_memory_index.hpp"

namespace {

struct Fixture {
    ir::Tokenizer tokenizer;
    ir::InMemoryIndex index;

    void add(std::uint32_t doc_id, const char* text) {
        const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(ir::StringView(text));
        index.add_document(doc_id, tokens);
    }
};

}

TEST(InMemoryIndex, EmptyIndexHasNoTerms) {
    ir::InMemoryIndex index;
    EXPECT_EQ(index.term_count(), 0u);
    EXPECT_EQ(index.posting_count(), 0u);
}

TEST(InMemoryIndex, SingleDocumentSingleTerm) {
    Fixture f;
    f.add(0, "астрономия");
    EXPECT_EQ(f.index.term_count(), 1u);
    EXPECT_EQ(f.index.posting_count(), 1u);

    const ir::TermEntry* entry = f.index.terms().find(ir::StringView("астрономия"));
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->postings.size(), 1u);
    EXPECT_EQ(entry->postings[0].document, 0u);
    EXPECT_EQ(entry->postings[0].frequency, 1u);
}

TEST(InMemoryIndex, CountsFrequencyWithinDocument) {
    Fixture f;
    f.add(0, "звезда звезда планета звезда");
    EXPECT_EQ(f.index.posting_count(), 2u);

    const ir::TermEntry* entry = f.index.terms().find(ir::StringView("звезда"));
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->postings.size(), 1u);
    EXPECT_EQ(entry->postings[0].frequency, 3u);
}

TEST(InMemoryIndex, SameTermInDifferentDocumentsGetsTwoPostings) {
    Fixture f;
    f.add(0, "планета");
    f.add(1, "планета");
    const ir::TermEntry* entry = f.index.terms().find(ir::StringView("планета"));
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->postings.size(), 2u);
    EXPECT_EQ(entry->postings[0].document, 0u);
    EXPECT_EQ(entry->postings[1].document, 1u);
}

TEST(InMemoryIndex, PostingsAreSortedByDocument) {
    Fixture f;
    f.add(5, "орбита");
    f.add(1, "орбита");
    f.add(3, "орбита");
    const ir::TermEntry* entry = f.index.terms().find(ir::StringView("орбита"));
    ASSERT_NE(entry, nullptr);

    EXPECT_EQ(entry->postings[0].document, 5u);
    EXPECT_EQ(entry->postings[1].document, 1u);
    EXPECT_EQ(entry->postings[2].document, 3u);
}

TEST(InMemoryIndex, StoresTermTextLengthInBytes) {
    Fixture f;
    f.add(0, "планета");
    const ir::TermEntry* entry = f.index.terms().find(ir::StringView("планета"));
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->text_length, 14u);
}

TEST(InMemoryIndex, IgnoresShortTokens) {
    Fixture f;
    f.add(0, "я и он");

    EXPECT_EQ(f.index.term_count(), 1u);
    EXPECT_NE(f.index.terms().find(ir::StringView("он")), nullptr);
}

TEST(InMemoryIndex, MultipleDocumentsAccumulate) {
    Fixture f;
    f.add(0, "солнце луна");
    f.add(1, "солнце земля");
    f.add(2, "луна земля");


    EXPECT_EQ(f.index.term_count(), 3u);
    EXPECT_EQ(f.index.posting_count(), 6u);

    const ir::TermEntry* sun = f.index.terms().find(ir::StringView("солнце"));
    ASSERT_NE(sun, nullptr);
    ASSERT_EQ(sun->postings.size(), 2u);
    EXPECT_EQ(sun->postings[0].document, 0u);
    EXPECT_EQ(sun->postings[1].document, 1u);
}

TEST(InMemoryIndex, NormalizesCaseAndYo) {
    Fixture f;
    f.add(0, "ЗВЕЗДА Ёлка");
    EXPECT_NE(f.index.terms().find(ir::StringView("звезда")), nullptr);
    EXPECT_NE(f.index.terms().find(ir::StringView("елка")), nullptr);
    EXPECT_EQ(f.index.terms().find(ir::StringView("Ёлка")), nullptr);
}
