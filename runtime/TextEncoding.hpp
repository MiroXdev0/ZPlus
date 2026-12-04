#pragma once

#include <string>
#include <string_view>

namespace zplus::encoding {

std::string percentEncode(std::string_view value);
std::string percentDecode(std::string_view value, bool plusAsSpace = false);

} // namespace zplus::encoding
