#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "ir/search/boolean_search.hpp"
#include "ir/search/tfidf.hpp"

namespace ir {

struct WebOptions {
    std::size_t page_size = 50;
    std::string index_dir;
    bool stem = false;
};


int serve_web(const WebOptions& options, unsigned short port);


std::string render_results_page(const DiskIndexReader& index, const std::string& query,
                                const BooleanSearcher& bool_searcher, const TfIdfRanker& ranker,
                                std::size_t page, std::size_t page_size);


std::string form_value(const std::string& body, const std::string& key);


std::string url_decode(const std::string& text);


std::string html_escape(const std::string& text);


std::string url_encode(const std::string& text);

}
