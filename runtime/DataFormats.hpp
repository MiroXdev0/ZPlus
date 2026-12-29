#pragma once

#include <cstdint>
#include <string>

namespace zplus::data {

std::string csvParse(const std::string& input, char delimiter = ',');
std::string csvSerialize(const std::string& rowsJson, char delimiter = ',');
std::string csvParseWithHeaders(const std::string& input, char delimiter = ',');
std::string csvField(const std::string& recordJson, const std::string& name);

std::size_t binaryLength(const std::string& hex);
std::int64_t binaryReadInteger(
    const std::string& hex, std::int64_t offset, std::int64_t width,
    bool littleEndian, bool signedValue);
std::string binaryWriteInteger(
    const std::string& hex, std::int64_t offset, std::int64_t width,
    std::int64_t value, bool littleEndian);
std::string binarySlice(const std::string& hex, std::int64_t offset, std::int64_t length);
std::string binaryAppend(const std::string& left, const std::string& right);
std::string binaryInsert(const std::string& hex, std::int64_t offset, const std::string& inserted);
std::string binaryRemove(const std::string& hex, std::int64_t offset, std::int64_t length);
std::string binaryCopy(const std::string& hex);
std::int64_t binaryCompare(const std::string& left, const std::string& right);
std::string binaryToHex(const std::string& hex);
std::string binaryFromHex(const std::string& text);
std::string binaryToBase64(const std::string& hex);
std::string binaryFromBase64(const std::string& text);
double binaryReadFloat(const std::string& hex, std::int64_t offset,
                       std::int64_t width, bool littleEndian);
std::string binaryWriteFloat(const std::string& hex, std::int64_t offset,
                             std::int64_t width, double value, bool littleEndian);

} // namespace zplus::data
