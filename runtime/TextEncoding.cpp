#include "TextEncoding.hpp"

#include <stdexcept>

namespace zplus::encoding {
namespace {

int hexValue(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

bool unreserved(unsigned char value) {
    return (value >= 'a' && value <= 'z') ||
        (value >= 'A' && value <= 'Z') ||
        (value >= '0' && value <= '9') || value == '-' || value == '.' ||
        value == '_' || value == '~';
}

} // namespace

std::string percentEncode(std::string_view value) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    if (value.size() > result.max_size() / 3) {
        throw std::length_error("percent-encoded text exceeds the supported size");
    }
    result.reserve(value.size() * 3);
    for (const unsigned char byte : value) {
        if (unreserved(byte)) {
            result.push_back(static_cast<char>(byte));
        } else {
            result.push_back('%');
            result.push_back(digits[byte >> 4]);
            result.push_back(digits[byte & 0x0f]);
        }
    }
    return result;
}

std::string percentDecode(std::string_view value, bool plusAsSpace) {
    std::string result;
    result.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] == '%') {
            if (index + 2 >= value.size()) {
                throw std::invalid_argument("malformed percent escape in URL component");
            }
            const int high = hexValue(value[index + 1]);
            const int low = hexValue(value[index + 2]);
            if (high < 0 || low < 0) {
                throw std::invalid_argument("malformed percent escape in URL component");
            }
            result.push_back(static_cast<char>((high << 4) | low));
            index += 2;
        } else if (plusAsSpace && value[index] == '+') {
            result.push_back(' ');
        } else {
            result.push_back(value[index]);
        }
    }
    return result;
}

} // namespace zplus::encoding
