#pragma once

#include <string>
#include <string_view>

namespace ir {


std::string json_extract_field(std::string_view line, std::string_view key);

bool looks_like_json_object(std::string_view line);

}
