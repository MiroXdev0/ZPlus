#pragma once
#include <cstdint>
#include <string>
namespace zplus::compression {
std::string compressHex(const std::string& hex, const std::string& format, std::int64_t level);
std::string decompressHex(const std::string& hex, const std::string& format, std::int64_t outputLimit);
}
