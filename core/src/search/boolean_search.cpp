#include "ir/search/boolean_search.hpp"

#include <algorithm>
#include <chrono>

namespace ir {

std::vector<std::uint32_t> intersect_sorted(const std::vector<std::uint32_t>& left,
                                            const std::vector<std::uint32_t>& right) {
    std::vector<std::uint32_t> result;
    result.reserve(std::min(left.size(), right.size()));
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < left.size() && j < right.size()) {
        if (left[i] < right[j]) {
            ++i;
        } else if (right[j] < left[i]) {
            ++j;
        } else {
            result.push_back(left[i]);
            ++i;
            ++j;
        }
    }
    return result;
}

std::vector<std::uint32_t> union_sorted(const std::vector<std::uint32_t>& left,
                                        const std::vector<std::uint32_t>& right) {
    std::vector<std::uint32_t> result;
    result.reserve(left.size() + right.size());
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < left.size() && j < right.size()) {
        if (left[i] < right[j]) {
            result.push_back(left[i++]);
        } else if (right[j] < left[i]) {
            result.push_back(right[j++]);
        } else {
            result.push_back(left[i]);
            ++i;
            ++j;
        }
    }
    while (i < left.size()) result.push_back(left[i++]);
    while (j < right.size()) result.push_back(right[j++]);
    return result;
}

std::vector<std::uint32_t> difference_sorted(const std::vector<std::uint32_t>& universe,
                                             const std::vector<std::uint32_t>& excluded) {
    std::vector<std::uint32_t> result;
    result.reserve(universe.size());
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < universe.size()) {
        while (j < excluded.size() && excluded[j] < universe[i]) {
            ++j;
        }
        if (j < excluded.size() && excluded[j] == universe[i]) {
            ++i;
            continue;
        }
        result.push_back(universe[i++]);
    }
    return result;
}

std::vector<std::uint32_t> BooleanSearcher::evaluate_phrase(const std::string& phrase,
                                                            std::uint64_t& postings_read) const {


    std::vector<std::string> terms;
    std::size_t start = 0;
    while (start < phrase.size()) {
        std::size_t end = phrase.find(' ', start);
        if (end == std::string::npos) {
            end = phrase.size();
        }
        if (end > start) {
            terms.emplace_back(phrase.substr(start, end - start));
        }
        start = end + 1;
    }
    if (terms.empty()) {
        return {};
    }
    std::vector<std::uint32_t> result;
    bool first = true;
    for (const std::string& term : terms) {
        const std::vector<Posting> postings = index_.postings(StringView(term.data(), term.size()));
        postings_read += postings.size();
        std::vector<std::uint32_t> documents;
        documents.reserve(postings.size());
        for (const Posting& posting : postings) {
            documents.push_back(posting.document);
        }
        if (first) {
            result = std::move(documents);
            first = false;
        } else {
            result = intersect_sorted(result, documents);
        }
        if (result.empty()) {
            return result;
        }
    }
    return result;
}

std::vector<std::uint32_t> BooleanSearcher::evaluate(const ParsedQuery& query, std::int32_t node,
                                                     std::uint64_t& postings_read) const {
    if (node < 0 || static_cast<std::size_t>(node) >= query.nodes.size()) {
        return {};
    }
    const QueryNode& current = query.nodes[static_cast<std::size_t>(node)];
    switch (current.type) {
        case QueryNodeType::Term: {
            const std::vector<Posting> postings =
                index_.postings(StringView(current.text.data(), current.text.size()));
            postings_read += postings.size();
            std::vector<std::uint32_t> documents;
            documents.reserve(postings.size());
            for (const Posting& posting : postings) {
                documents.push_back(posting.document);
            }
            return documents;
        }
        case QueryNodeType::Phrase:
            return evaluate_phrase(current.text, postings_read);
        case QueryNodeType::And:
            return intersect_sorted(evaluate(query, current.left, postings_read),
                                    evaluate(query, current.right, postings_read));
        case QueryNodeType::Or:
            return union_sorted(evaluate(query, current.left, postings_read),
                                evaluate(query, current.right, postings_read));
        case QueryNodeType::Not: {


            std::vector<std::uint32_t> universe = index_.document_ids();
            std::sort(universe.begin(), universe.end());
            return difference_sorted(universe, evaluate(query, current.left, postings_read));
        }
    }
    return {};
}

SearchResult BooleanSearcher::search(StringView query_text, std::size_t limit) const {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    const ParsedQuery parsed = parse_query(query_text, options_);
    if (!parsed.ok) {
        result.error = parsed.error.empty() ? "не удалось разобрать запрос" : parsed.error;
        return result;
    }

    std::uint64_t postings_read = 0;
    std::vector<std::uint32_t> documents = evaluate(parsed, parsed.root(), postings_read);
    std::sort(documents.begin(), documents.end());
    documents.erase(std::unique(documents.begin(), documents.end()), documents.end());

    result.candidates = documents.size();
    result.postings_read = postings_read;
    const std::size_t count = limit == 0 ? documents.size() : std::min(limit, documents.size());
    result.hits.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        SearchHit hit;
        hit.document = documents[i];
        if (const ForwardRecord* record = index_.document(documents[i])) {
            hit.title = record->title;
            hit.url = record->url;
        }
        result.hits.push_back(std::move(hit));
    }
    result.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    result.ok = true;
    return result;
}

}
