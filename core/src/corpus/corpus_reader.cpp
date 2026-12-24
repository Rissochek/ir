#include "ir/corpus/corpus_reader.hpp"

#include <cstdint>

#include "ir/text/utf8.hpp"

namespace ir {
namespace {


void append_unicode_escape(std::string& out, std::size_t& index, const std::string_view line) {
    auto hex_value = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    auto read4 = [&](std::size_t at) -> std::uint32_t {
        std::uint32_t value = 0;
        for (int k = 0; k < 4; ++k) {
            const int digit = hex_value(line[at + static_cast<std::size_t>(k)]);
            if (digit < 0) {
                return 0xFFFFFFFFu;
            }
            value = (value << 4) | static_cast<std::uint32_t>(digit);
        }
        return value;
    };

    std::uint32_t codepoint = read4(index + 1);
    if (codepoint == 0xFFFFFFFFu) {
        return;
    }
    index += 4;
    if (codepoint >= 0xD800 && codepoint <= 0xDBFF && index + 6 < line.size() &&
        line[index + 1] == '\\' && line[index + 2] == 'u') {
        const std::uint32_t low = read4(index + 3);
        if (low >= 0xDC00 && low <= 0xDFFF) {
            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
            index += 6;
        }
    }
    char buffer[4];
    const std::size_t length = utf8_encode(codepoint, buffer);
    out.append(buffer, length);
}

}

std::string json_extract_field(std::string_view line, std::string_view key) {
    std::string pattern;
    pattern.reserve(key.size() + 3);
    pattern.push_back('"');
    pattern.append(key.data(), key.size());
    pattern.push_back('"');

    const std::size_t key_position = line.find(std::string_view(pattern));
    if (key_position == std::string_view::npos) {
        return {};
    }
    const std::size_t colon = line.find(':', key_position + pattern.size());
    if (colon == std::string_view::npos) {
        return {};
    }

    std::size_t cursor = colon + 1;
    while (cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t')) {
        ++cursor;
    }
    if (cursor >= line.size()) {
        return {};
    }


    if (line[cursor] != '"') {
        const std::size_t start = cursor;
        while (cursor < line.size() && line[cursor] != ',' && line[cursor] != '}' &&
               line[cursor] != ' ' && line[cursor] != '\n') {
            ++cursor;
        }
        return std::string(line.substr(start, cursor - start));
    }

    std::string out;
    out.reserve(line.size() / 2);
    for (std::size_t i = cursor + 1; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            break;
        }
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (i + 1 >= line.size()) {
            break;
        }
        const char escaped = line[++i];
        switch (escaped) {
            case 'n': out.push_back('\n'); break;
            case 't': out.push_back('\t'); break;
            case 'r': out.push_back('\r'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'u':
                append_unicode_escape(out, i, line);
                break;
            default:
                out.push_back(escaped);
                break;
        }
    }
    return out;
}

bool looks_like_json_object(std::string_view line) {
    for (const char c : line) {
        if (c == '{') {
            return true;
        }
        if (c != ' ' && c != '\t' && c != '\r') {
            return false;
        }
    }
    return false;
}

}
