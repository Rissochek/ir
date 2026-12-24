#include "ir/search/tfidf.hpp"

#include <algorithm>
#include <chrono>

#include "ir/search/boolean_search.hpp"
#include "ir/search/query_parser.hpp"

namespace ir {
namespace {

std::vector<Posting> postings_of(const DiskIndexReader& index, StringView term) {
    return index.postings(term);
}

void add_term(std::vector<std::string>& terms, const std::string& term) {
    if (term.empty()) {
        return;
    }
    for (const std::string& existing : terms) {
        if (existing == term) {
            return;
        }
    }
    terms.push_back(term);
}


void collect_positive_terms(const ParsedQuery& query, std::int32_t node, bool negated,
                            std::vector<std::string>& terms) {
    if (node < 0 || static_cast<std::size_t>(node) >= query.nodes.size()) {
        return;
    }
    const QueryNode& current = query.nodes[static_cast<std::size_t>(node)];
    switch (current.type) {
        case QueryNodeType::Term:
            if (!negated) {
                add_term(terms, current.text);
            }
            return;
        case QueryNodeType::Phrase:
            if (!negated) {
                std::size_t start = 0;
                while (start < current.text.size()) {
                    std::size_t end = current.text.find(' ', start);
                    if (end == std::string::npos) {
                        end = current.text.size();
                    }
                    if (end > start) {
                        add_term(terms, current.text.substr(start, end - start));
                    }
                    start = end + 1;
                }
            }
            return;
        case QueryNodeType::Not:
            collect_positive_terms(query, current.left, !negated, terms);
            return;
        case QueryNodeType::And:
        case QueryNodeType::Or:
            collect_positive_terms(query, current.left, negated, terms);
            collect_positive_terms(query, current.right, negated, terms);
            return;
    }
}

RankedResult finish(const DiskIndexReader& index, std::unordered_map<std::uint32_t, double> scores,
                    std::size_t limit, std::uint64_t postings_read,
                    std::chrono::steady_clock::time_point started) {
    RankedResult result;
    result.candidates = scores.size();
    result.postings_read = postings_read;
    result.hits.reserve(scores.size());
    for (const auto& entry : scores) {
        const double norm = index.document_norm(entry.first);
        RankedHit hit;
        hit.document = entry.first;
        hit.score = norm > 0.0 ? entry.second / norm : entry.second;
        result.hits.push_back(std::move(hit));
    }
    std::sort(result.hits.begin(), result.hits.end(),
              [](const RankedHit& left, const RankedHit& right) {
                  if (left.score != right.score) {
                      return left.score > right.score;
                  }
                  return left.document < right.document;
              });
    if (limit != 0 && result.hits.size() > limit) {
        result.hits.resize(limit);
    }
    for (RankedHit& hit : result.hits) {
        if (const ForwardRecord* record = index.document(hit.document)) {
            hit.title = record->title;
            hit.url = record->url;
        }
    }
    result.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    result.ok = true;
    return result;
}

}

RankedResult TfIdfRanker::search(StringView query_text, std::size_t limit) const {
    const auto started = std::chrono::steady_clock::now();

    if (query_has_operators(query_text)) {
        const BooleanSearcher boolean(index_, options_);
        const SearchResult filtered = boolean.search(query_text, 0);
        RankedResult result;
        if (!filtered.ok) {
            result.error = filtered.error;
            return result;
        }
        const ParsedQuery parsed = parse_query(query_text, options_);
        std::vector<std::string> terms;
        if (parsed.ok) {
            collect_positive_terms(parsed, parsed.root(), false, terms);
        }
        std::unordered_map<std::uint32_t, double> scores;
        scores.reserve(filtered.hits.size() * 2);
        for (const SearchHit& hit : filtered.hits) {
            scores.emplace(hit.document, 0.0);
        }
        std::uint64_t postings_read = filtered.postings_read;
        const std::uint32_t document_count = index_.stats().doc_count;
        for (const std::string& term : terms) {
            std::uint32_t df = 0;
            if (!index_.term_stats(StringView(term.data(), term.size()), &df, nullptr)) {
                continue;
            }
            const std::vector<Posting> postings =
                postings_of(index_, StringView(term.data(), term.size()));
            postings_read += postings.size();
            const double idf = idf_weight(document_count, df);
            for (const Posting& posting : postings) {
                const auto found = scores.find(posting.document);
                if (found == scores.end()) {
                    continue;
                }
                found->second += tf_weight(posting.frequency) * idf;
            }
        }
        return finish(index_, std::move(scores), limit, postings_read, started);
    }

    Tokenizer tokenizer(options_);
    const Vector<Token>& query_tokens = tokenizer.tokenize(query_text);

    std::vector<std::string> terms;
    std::vector<std::uint32_t> term_df;
    bool saw_token = false;
    for (const Token& token : query_tokens) {
        if (token.text.empty()) {
            continue;
        }
        saw_token = true;
        const std::string term(token.text.data(), token.text.size());
        bool seen = false;
        for (const std::string& existing : terms) {
            if (existing == term) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        std::uint32_t df = 0;
        if (!index_.term_stats(StringView(term.data(), term.size()), &df, nullptr)) {
            continue;
        }
        terms.push_back(term);
        term_df.push_back(df);
    }
    if (!saw_token) {
        RankedResult result;
        result.error = "запрос не содержит термов";
        return result;
    }
    if (terms.empty()) {
        RankedResult result;
        result.ok = true;
        result.seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        return result;
    }

    const std::uint32_t document_count = index_.stats().doc_count;
    std::unordered_map<std::uint32_t, double> scores;
    std::uint64_t postings_read = 0;
    for (std::size_t index = 0; index < terms.size(); ++index) {
        const std::vector<Posting> postings =
            postings_of(index_, StringView(terms[index].data(), terms[index].size()));
        postings_read += postings.size();
        const double idf = idf_weight(document_count, term_df[index]);
        for (const Posting& posting : postings) {
            scores[posting.document] += tf_weight(posting.frequency) * idf;
        }
    }
    return finish(index_, std::move(scores), limit, postings_read, started);
}

}
