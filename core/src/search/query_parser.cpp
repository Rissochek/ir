#include "ir/search/query_parser.hpp"

#include <cctype>

#include "ir/text/utf8.hpp"

namespace ir {
namespace {

struct Lexeme {
    enum class Kind { Word, Phrase, And, Or, Not, LeftParen, RightParen, End } kind = Kind::End;
    std::string text;
    std::uint32_t position = 0;
};

bool is_ascii_upper_word(StringView word) {
    if (word.empty()) {
        return false;
    }
    for (std::size_t i = 0; i < word.size(); ++i) {
        const char c = word[i];
        if (c >= 'a' && c <= 'z') {
            return false;
        }
    }
    return true;
}

class Lexer {
public:
    Lexer(StringView input, const TokenizerOptions& options) : input_(input), tokenizer_(options) {}

    Lexeme next() {
        skip_spaces();
        Lexeme lexeme;
        lexeme.position = static_cast<std::uint32_t>(offset_);
        if (offset_ >= input_.size()) {
            lexeme.kind = Lexeme::Kind::End;
            return lexeme;
        }
        const char c = input_[offset_];
        if (c == '(') {
            ++offset_;
            lexeme.kind = Lexeme::Kind::LeftParen;
            return lexeme;
        }
        if (c == ')') {
            ++offset_;
            lexeme.kind = Lexeme::Kind::RightParen;
            return lexeme;
        }
        if (c == '&') {
            ++offset_;


            if (offset_ < input_.size() && input_[offset_] == '&') {
                ++offset_;
            }
            lexeme.kind = Lexeme::Kind::And;
            return lexeme;
        }
        if (c == '|') {
            ++offset_;
            if (offset_ < input_.size() && input_[offset_] == '|') {
                ++offset_;
            }
            lexeme.kind = Lexeme::Kind::Or;
            return lexeme;
        }
        if (c == '!') {
            ++offset_;
            lexeme.kind = Lexeme::Kind::Not;
            return lexeme;
        }
        if (c == '"') {
            return read_phrase();
        }
        return read_word();
    }

private:
    void skip_spaces() {
        while (offset_ < input_.size()) {
            const char c = input_[offset_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                break;
            }
            ++offset_;
        }
    }


    Lexeme read_phrase() {
        Lexeme lexeme;
        lexeme.kind = Lexeme::Kind::Phrase;
        lexeme.position = static_cast<std::uint32_t>(offset_);
        ++offset_;
        const std::size_t begin = offset_;
        while (offset_ < input_.size() && input_[offset_] != '"') {
            ++offset_;
        }
        const StringView raw = input_.substr(begin, offset_ - begin);
        if (offset_ < input_.size()) {
            ++offset_;
        }
        const Vector<Token>& tokens = tokenizer_.tokenize(raw);
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            if (i > 0) {
                lexeme.text.push_back(' ');
            }
            lexeme.text.append(tokens[i].text.data(), tokens[i].text.size());
        }
        return lexeme;
    }

    Lexeme read_word() {
        Lexeme lexeme;
        lexeme.kind = Lexeme::Kind::Word;
        lexeme.position = static_cast<std::uint32_t>(offset_);
        const std::size_t begin = offset_;
        while (offset_ < input_.size()) {
            const char c = input_[offset_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '(' || c == ')' ||
                c == '"' || c == '&' || c == '|' || c == '!') {
                break;
            }
            ++offset_;
        }
        const StringView raw = input_.substr(begin, offset_ - begin);
        if (raw == StringView("AND") || raw == StringView("and")) {
            lexeme.kind = Lexeme::Kind::And;
            return lexeme;
        }
        if (raw == StringView("OR") || raw == StringView("or")) {
            lexeme.kind = Lexeme::Kind::Or;
            return lexeme;
        }
        if (raw == StringView("NOT") || raw == StringView("not")) {
            lexeme.kind = Lexeme::Kind::Not;
            return lexeme;
        }


        const Vector<Token>& tokens = tokenizer_.tokenize(raw);
        if (!tokens.empty()) {
            lexeme.text.assign(tokens[0].text.data(), tokens[0].text.size());
        }
        if (lexeme.text.empty()) {


            lexeme.kind = Lexeme::Kind::Word;
        }
        return lexeme;
    }

    StringView input_;
    Tokenizer tokenizer_;
    std::size_t offset_ = 0;
};

class Parser {
public:
    explicit Parser(ParsedQuery& query) : query_(query) {}

    std::int32_t add_node(QueryNodeType type, const std::string& text, std::uint32_t position) {
        QueryNode node;
        node.type = type;
        node.text = text;
        node.position = position;
        query_.nodes.push_back(std::move(node));
        return static_cast<std::int32_t>(query_.nodes.size() - 1);
    }

    std::int32_t add_binary(QueryNodeType type, std::int32_t left, std::int32_t right,
                            std::uint32_t position) {
        const std::int32_t index = add_node(type, "", position);
        query_.nodes[index].left = left;
        query_.nodes[index].right = right;
        return index;
    }

private:
    ParsedQuery& query_;
};


class ParserImpl {
public:
    ParserImpl(Lexer& lexer, ParsedQuery& query) : lexer_(lexer), query_(query) {}

    std::int32_t parse() {
        current_ = lexer_.next();
        const std::int32_t root = parse_or();
        if (current_.kind != Lexeme::Kind::End && query_.error.empty()) {
            query_.error = "неожиданный токен в позиции " + std::to_string(current_.position);
        }
        return root;
    }

private:
    void advance() { current_ = lexer_.next(); }

    bool at_and() const {
        return current_.kind == Lexeme::Kind::And || current_.kind == Lexeme::Kind::Word ||
               current_.kind == Lexeme::Kind::Phrase || current_.kind == Lexeme::Kind::LeftParen ||
               current_.kind == Lexeme::Kind::Not;
    }

    std::int32_t make(QueryNodeType type, const std::string& text, std::uint32_t position) {
        QueryNode node;
        node.type = type;
        node.text = text;
        node.position = position;
        query_.nodes.push_back(std::move(node));
        return static_cast<std::int32_t>(query_.nodes.size() - 1);
    }

    std::int32_t make_binary(QueryNodeType type, std::int32_t left, std::int32_t right,
                             std::uint32_t position) {
        const std::int32_t index = make(type, "", position);
        query_.nodes[index].left = left;
        query_.nodes[index].right = right;
        return index;
    }

    std::int32_t parse_or() {
        std::int32_t left = parse_and();
        while (current_.kind == Lexeme::Kind::Or) {
            const std::uint32_t position = current_.position;
            advance();
            const std::int32_t right = parse_and();
            if (left < 0 || right < 0) {
                return -1;
            }
            left = make_binary(QueryNodeType::Or, left, right, position);
        }
        return left;
    }

    std::int32_t parse_and() {
        std::int32_t left = parse_not();

        while (true) {
            if (current_.kind == Lexeme::Kind::And) {
                const std::uint32_t position = current_.position;
                advance();
                const std::int32_t right = parse_not();
                if (left < 0 || right < 0) {
                    return -1;
                }
                left = make_binary(QueryNodeType::And, left, right, position);
                continue;
            }
            if (at_and()) {
                const std::uint32_t position = current_.position;
                const std::int32_t right = parse_not();
                if (left < 0 || right < 0) {
                    return -1;
                }
                left = make_binary(QueryNodeType::And, left, right, position);
                continue;
            }
            break;
        }
        return left;
    }

    std::int32_t parse_not() {
        if (current_.kind == Lexeme::Kind::Not) {
            const std::uint32_t position = current_.position;
            advance();
            const std::int32_t child = parse_not();
            if (child < 0) {
                return -1;
            }
            const std::int32_t index = make(QueryNodeType::Not, "", position);
            query_.nodes[index].left = child;
            return index;
        }
        return parse_primary();
    }

    std::int32_t parse_primary() {
        if (current_.kind == Lexeme::Kind::LeftParen) {
            advance();
            const std::int32_t inner = parse_or();
            if (current_.kind != Lexeme::Kind::RightParen) {
                query_.error = "не закрыта скобка, открытая в позиции " +
                               std::to_string(current_.position);
                return -1;
            }
            advance();
            return inner;
        }
        if (current_.kind == Lexeme::Kind::Word) {
            const std::string text = current_.text;
            const std::uint32_t position = current_.position;
            advance();
            if (text.empty()) {

                return parse_primary();
            }
            return make(QueryNodeType::Term, text, position);
        }
        if (current_.kind == Lexeme::Kind::Phrase) {
            const std::string text = current_.text;
            const std::uint32_t position = current_.position;
            advance();
            if (text.empty()) {
                query_.error = "пустая фраза в позиции " + std::to_string(position);
                return -1;
            }
            return make(QueryNodeType::Phrase, text, position);
        }
        query_.error = "ожидался терм в позиции " + std::to_string(current_.position);
        return -1;
    }

    Lexer& lexer_;
    ParsedQuery& query_;
    Lexeme current_;
};

}

bool query_has_operators(StringView input) {
    std::size_t offset = 0;
    while (offset < input.size()) {
        const char symbol = input[offset];
        if (symbol == '&' || symbol == '|' || symbol == '!' || symbol == '(' || symbol == ')' ||
            symbol == '"') {
            return true;
        }
        if (symbol == ' ' || symbol == '\t' || symbol == '\n' || symbol == '\r') {
            ++offset;
            continue;
        }
        const std::size_t begin = offset;
        while (offset < input.size()) {
            const char next = input[offset];
            if (next == ' ' || next == '\t' || next == '\n' || next == '\r' || next == '&' ||
                next == '|' || next == '!' || next == '(' || next == ')' || next == '"') {
                break;
            }
            ++offset;
        }
        const StringView word = input.substr(begin, offset - begin);
        if (word.size() == 2 || word.size() == 3) {
            char lowered[3] = {};
            for (std::size_t i = 0; i < word.size(); ++i) {
                const char character = word[i];
                lowered[i] = (character >= 'A' && character <= 'Z')
                                 ? static_cast<char>(character - 'A' + 'a')
                                 : character;
            }
            const StringView token(lowered, word.size());
            if (token == StringView("and") || token == StringView("or") ||
                token == StringView("not")) {
                return true;
            }
        }
    }
    return false;
}

ParsedQuery parse_query(StringView input, const TokenizerOptions& options) {
    ParsedQuery query;
    Lexer lexer(input, options);
    ParserImpl parser(lexer, query);
    const std::int32_t root = parser.parse();
    query.ok = query.error.empty() && root >= 0;
    return query;
}

std::string query_to_string(const ParsedQuery& query) {
    if (query.nodes.empty()) {
        return query.ok ? "" : ("error: " + query.error);
    }

    struct Printer {
        const Vector<QueryNode>& nodes;

        std::string print(std::int32_t index, int depth) const {
            if (index < 0 || static_cast<std::size_t>(index) >= nodes.size() || depth > 64) {
                return "?";
            }
            const QueryNode& node = nodes[static_cast<std::size_t>(index)];
            switch (node.type) {
                case QueryNodeType::Term:
                    return node.text;
                case QueryNodeType::Phrase:
                    return "\"" + node.text + "\"";
                case QueryNodeType::And:
                    return "(AND " + print(node.left, depth + 1) + " " + print(node.right, depth + 1) +
                           ")";
                case QueryNodeType::Or:
                    return "(OR " + print(node.left, depth + 1) + " " + print(node.right, depth + 1) +
                           ")";
                case QueryNodeType::Not:
                    return "(NOT " + print(node.left, depth + 1) + ")";
            }
            return "?";
        }
    };
    const Printer printer{query.nodes};
    return printer.print(query.root(), 0);
}

}
