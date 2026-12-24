#pragma once

#include <cstdint>
#include <functional>

#include "ir/ds/string_view.hpp"

namespace ir {


struct PageRecord {
    std::uint32_t id = 0;
    std::uint32_t namespace_id = 0;
    StringView title;
};


struct CategoryLink {
    std::uint32_t page_id = 0;
    StringView category;
};


std::uint64_t parse_page_dump(const char* data, std::size_t size,
                              const std::function<void(const PageRecord&)>& on_page);


std::uint64_t parse_categorylinks_dump(const char* data, std::size_t size,
                                       const std::function<void(const CategoryLink&)>& on_link);


StringView normalize_category_title(StringView title, char* scratch, std::size_t capacity);

}
