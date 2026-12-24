#include "ir/corpus/wiki_dump.hpp"

#include "ir/text/utf8.hpp"

namespace ir {
namespace {


struct SqlString {
    StringView value;
    std::size_t next = 0;
    bool ok = false;
};

SqlString parse_sql_string(const char* data, std::size_t size, std::size_t start) {
    if (start >= size || data[start] != '\'') {
        return {};
    }
    std::size_t i = start + 1;
    const std::size_t begin = i;
    while (i < size) {
        if (data[i] == '\\') {
            i += 2;
            continue;
        }
        if (data[i] == '\'') {
            if (i + 1 < size && data[i + 1] == '\'') {
                i += 2;
                continue;
            }
            return SqlString{StringView(data + begin, i - begin), i + 1, true};
        }
        ++i;
    }
    return {};
}

std::uint32_t parse_u32(const char* data, std::size_t size, std::size_t& i) {
    std::uint32_t value = 0;
    bool any = false;
    while (i < size && data[i] >= '0' && data[i] <= '9') {
        value = value * 10 + static_cast<std::uint32_t>(data[i] - '0');
        ++i;
        any = true;
    }
    if (!any) {
        return 0;
    }
    return value;
}

}

std::uint64_t parse_page_dump(const char* data, std::size_t size,
                              const std::function<void(const PageRecord&)>& on_page) {
    std::uint64_t count = 0;
    std::size_t i = 0;

    while (i < size) {
        const char c = data[i];
        if (c != '(') {
            ++i;
            continue;
        }
        std::size_t j = i + 1;

        while (j < size && (data[j] == ' ' || data[j] == '\n' || data[j] == '\r')) {
            ++j;
        }
        if (j >= size || data[j] < '0' || data[j] > '9') {
            ++i;
            continue;
        }
        PageRecord record;
        record.id = parse_u32(data, size, j);
        if (j >= size || data[j] != ',') {
            ++i;
            continue;
        }
        ++j;
        while (j < size && (data[j] == ' ' || data[j] == '\n' || data[j] == '\r')) {
            ++j;
        }
        if (j >= size || data[j] < '0' || data[j] > '9') {
            ++i;
            continue;
        }
        record.namespace_id = parse_u32(data, size, j);
        if (j >= size || data[j] != ',') {
            ++i;
            continue;
        }
        ++j;
        while (j < size && (data[j] == ' ' || data[j] == '\n' || data[j] == '\r')) {
            ++j;
        }
        const SqlString title = parse_sql_string(data, size, j);
        if (!title.ok) {
            ++i;
            continue;
        }
        record.title = title.value;
        ++count;
        on_page(record);
        i = title.next;
    }
    return count;
}

std::uint64_t parse_categorylinks_dump(const char* data, std::size_t size,
                                       const std::function<void(const CategoryLink&)>& on_link) {
    std::uint64_t count = 0;
    std::size_t i = 0;
    while (i < size) {
        if (data[i] != '(') {
            ++i;
            continue;
        }
        std::size_t j = i + 1;
        while (j < size && (data[j] == ' ' || data[j] == '\n' || data[j] == '\r')) {
            ++j;
        }
        if (j >= size || data[j] < '0' || data[j] > '9') {
            ++i;
            continue;
        }
        CategoryLink link;
        link.page_id = parse_u32(data, size, j);
        if (j >= size || data[j] != ',') {
            ++i;
            continue;
        }
        ++j;
        while (j < size && (data[j] == ' ' || data[j] == '\n' || data[j] == '\r')) {
            ++j;
        }
        const SqlString category = parse_sql_string(data, size, j);
        if (!category.ok) {
            ++i;
            continue;
        }
        link.category = category.value;
        ++count;
        on_link(link);
        i = category.next;
    }
    return count;
}

StringView normalize_category_title(StringView title, char* scratch, std::size_t capacity) {
    static const StringView kPrefix("Категория:");
    const StringView stripped = title.starts_with(kPrefix) ? title.substr(kPrefix.size()) : title;

    std::size_t written = 0;
    std::size_t offset = 0;
    while (offset < stripped.size()) {
        const Decoded decoded = utf8_decode(stripped, offset);
        if (decoded.length == 0) {
            break;
        }
        if (is_space(decoded.codepoint)) {
            if (written < capacity) {
                scratch[written] = '_';
                ++written;
            }
        } else {
            if (written + decoded.length > capacity) {
                break;
            }
            for (std::size_t k = 0; k < decoded.length; ++k) {
                scratch[written + k] = stripped[offset + k];
            }
            written += decoded.length;
        }
        offset += decoded.length;
    }
    return StringView(scratch, written);
}

}
