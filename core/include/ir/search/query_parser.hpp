#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"
#include "ir/text/tokenizer.hpp"

namespace ir {

enum class QueryNodeType : std::uint8_t {
    Term,
    Phrase,
    And,
    Or,
    Not,
};

struct QueryNode {
    QueryNodeType type = QueryNodeType::Term;

    std::int32_t left = -1;
    std::int32_t right = -1;

    std::string text;

    std::uint32_t position = 0;
};

struct ParsedQuery {
    Vector<QueryNode> nodes;
    std::string error;
    bool ok = false;

    [[nodiscard]] std::int32_t root() const {
        return nodes.empty() ? -1 : static_cast<std::int32_t>(nodes.size() - 1);
    }
};


ParsedQuery parse_query(StringView input, const TokenizerOptions& options);


bool query_has_operators(StringView input);


std::string query_to_string(const ParsedQuery& query);

}
