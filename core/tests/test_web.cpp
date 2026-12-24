#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "ir/index/index_builder.hpp"
#include "ir/search/boolean_search.hpp"
#include "ir/search/tfidf.hpp"
#include "ir/text/tokenizer.hpp"
#include "web_server.hpp"

namespace {

TEST(WebForms, DecodesPercentAndPlus) {
    EXPECT_EQ(ir::url_decode("%D0%B7%D0%B2%D0%B5%D0%B7%D0%B4%D0%B0"), "звезда");
    EXPECT_EQ(ir::url_decode("a+b"), "a b");
    EXPECT_EQ(ir::url_decode("100%25"), "100%");

    EXPECT_EQ(ir::url_decode("100%"), "100%");
    EXPECT_EQ(ir::url_decode("%ZZ"), "%ZZ");
}

TEST(WebForms, EncodesForLinks) {
    EXPECT_EQ(ir::url_encode("звезда"), "%D0%B7%D0%B2%D0%B5%D0%B7%D0%B4%D0%B0");
    EXPECT_EQ(ir::url_encode("a b"), "a%20b");
    EXPECT_EQ(ir::url_encode("a-b_c.d~e"), "a-b_c.d~e");
}

TEST(WebForms, ExtractsValueByKey) {
    EXPECT_EQ(ir::form_value("q=star&page=2", "q"), "star");
    EXPECT_EQ(ir::form_value("q=star&page=2", "page"), "2");
    EXPECT_EQ(ir::form_value("page=2&q=star", "q"), "star");
    EXPECT_EQ(ir::form_value("query=x&q=y", "q"), "y");
    EXPECT_EQ(ir::form_value("q=", "q"), "");
    EXPECT_EQ(ir::form_value("other=1", "q"), "");
}

TEST(WebForms, EscapesHtml) {
    EXPECT_EQ(ir::html_escape("<b>&\"'"), "&lt;b&gt;&amp;&quot;&#39;");
    EXPECT_EQ(ir::html_escape("звезда"), "звезда");
}


class SmallIndex {
public:
    SmallIndex() : temp_(std::filesystem::temp_directory_path() / "ir_web_test") {
        std::filesystem::remove_all(temp_);
        std::filesystem::create_directories(temp_);
        const std::string index_dir = (temp_ / "index").string();
        ir::IndexBuilder builder;
        ir::BuildOptions options;
        if (!builder.open((temp_ / "work").c_str(), options)) {
            return;
        }
        ir::TokenizerOptions tokenizer_options;
        tokenizer_options.stem = true;
        ir::Tokenizer tokenizer(tokenizer_options);
        const std::vector<std::pair<std::string, std::string>> documents = {
            {"Звезда", "звезда это массивный объект"},
            {"Планета", "планета обращается вокруг звезды"},
            {"Галактика", "галактика это система из звезд"},
        };
        for (std::size_t i = 0; i < documents.size(); ++i) {
            const auto& document = documents[i];
            const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(
                ir::StringView(document.second.data(), document.second.size()));
            if (!builder.add_document(static_cast<std::uint32_t>(i + 1),
                                      ir::StringView(document.first.data(), document.first.size()),
                                      ir::StringView("https://example.org/doc"),
                                      ir::StringView("test"), tokens)) {
                return;
            }
        }
        if (!builder.finish(index_dir.c_str(), nullptr)) {
            return;
        }
        opened_ = reader_.open(index_dir.c_str());
        tokenizer_options_.stem = true;
    }

    ~SmallIndex() { std::filesystem::remove_all(temp_); }

    [[nodiscard]] bool ok() const { return opened_; }
    [[nodiscard]] const ir::DiskIndexReader& reader() const { return reader_; }
    [[nodiscard]] ir::TokenizerOptions options() const { return tokenizer_options_; }

private:
    std::filesystem::path temp_;
    ir::DiskIndexReader reader_;
    ir::TokenizerOptions tokenizer_options_;
    bool opened_ = false;
};

TEST(WebPage, EmptyQueryShowsFormOnly) {
    SmallIndex index;
    ASSERT_TRUE(index.ok());
    const ir::BooleanSearcher bool_searcher(index.reader(), index.options());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const std::string page = ir::render_results_page(index.reader(), "", bool_searcher, ranker, 0, 50);
    EXPECT_NE(page.find("<form"), std::string::npos);
    EXPECT_NE(page.find("Введите запрос"), std::string::npos);
    EXPECT_EQ(page.find("<ol"), std::string::npos);
}

TEST(WebPage, RankedQueryRendersTitlesAndLinks) {
    SmallIndex index;
    ASSERT_TRUE(index.ok());
    const ir::BooleanSearcher bool_searcher(index.reader(), index.options());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const std::string page =
        ir::render_results_page(index.reader(), "звезда", bool_searcher, ranker, 0, 50);
    EXPECT_NE(page.find("Ранжирование TF-IDF"), std::string::npos);
    EXPECT_NE(page.find("Звезда"), std::string::npos);
    EXPECT_NE(page.find("https://example.org/doc"), std::string::npos);
    EXPECT_EQ(page.find("Булев поиск"), std::string::npos);
}

TEST(WebPage, BooleanQueryUsesBooleanPath) {
    SmallIndex index;
    ASSERT_TRUE(index.ok());
    const ir::BooleanSearcher bool_searcher(index.reader(), index.options());
    const ir::TfIdfRanker ranker(index.reader(), index.options());
    const std::string page = ir::render_results_page(index.reader(), "звезда OR планета",
                                                    bool_searcher, ranker, 0, 50);
    EXPECT_NE(page.find("Булев поиск"), std::string::npos);
    EXPECT_EQ(page.find("Ранжирование TF-IDF"), std::string::npos);
}

TEST(WebPage, PaginationLinksKeepQuery) {
    SmallIndex index;
    ASSERT_TRUE(index.ok());
    const ir::BooleanSearcher bool_searcher(index.reader(), index.options());
    const ir::TfIdfRanker ranker(index.reader(), index.options());

    const std::string page =
        ir::render_results_page(index.reader(), "звезда", bool_searcher, ranker, 0, 1);
    EXPECT_NE(page.find("page=1"), std::string::npos);
    EXPECT_NE(page.find("q=%D0%B7%D0%B2%D0%B5%D0%B7%D0%B4%D0%B0"), std::string::npos);
    EXPECT_NE(page.find("страница 1 из 3"), std::string::npos);
}

TEST(WebPage, TitlesAreEscaped) {
    SmallIndex index;
    ASSERT_TRUE(index.ok());
    const ir::BooleanSearcher bool_searcher(index.reader(), index.options());
    const ir::TfIdfRanker ranker(index.reader(), index.options());

    const std::string page = ir::render_results_page(index.reader(), "звезда <script>",
                                                     bool_searcher, ranker, 0, 50);
    EXPECT_EQ(page.find("<script>"), std::string::npos);
    EXPECT_NE(page.find("&lt;script&gt;"), std::string::npos);
}

TEST(WebPage, ParseErrorIsReported) {
    SmallIndex index;
    ASSERT_TRUE(index.ok());
    const ir::BooleanSearcher bool_searcher(index.reader(), index.options());
    const ir::TfIdfRanker ranker(index.reader(), index.options());


    const std::string page =
        ir::render_results_page(index.reader(), "(звезда", bool_searcher, ranker, 0, 50);
    EXPECT_NE(page.find("Ошибка запроса"), std::string::npos);
}}
