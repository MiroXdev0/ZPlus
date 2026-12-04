#include "DataFormats.hpp"

#include "Json.hpp"
#include "Base64.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <limits>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace zplus::data {
namespace {

int hexNibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    throw std::invalid_argument("binary data must be an even-length hexadecimal string");
}

std::vector<std::uint8_t> decodeHex(const std::string& value) {
    if ((value.size() & 1U) != 0) {
        throw std::invalid_argument("binary data must be an even-length hexadecimal string");
    }
    std::vector<std::uint8_t> result;
    result.reserve(value.size() / 2);
    for (std::size_t index = 0; index < value.size(); index += 2) {
        result.push_back(static_cast<std::uint8_t>((hexNibble(value[index]) << 4) |
                                                   hexNibble(value[index + 1])));
    }
    return result;
}

std::string encodeHex(const std::vector<std::uint8_t>& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.resize(bytes.size() * 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        result[i * 2] = digits[bytes[i] >> 4];
        result[i * 2 + 1] = digits[bytes[i] & 15];
    }
    return result;
}

void validateDelimiter(char delimiter) {
    if (delimiter == '"' || delimiter == '\r' || delimiter == '\n' || delimiter == '\0') {
        throw std::invalid_argument("CSV delimiter cannot be a quote, line break, or NUL");
    }
}

} // namespace

std::string csvParse(const std::string& input, char delimiter) {
    validateDelimiter(delimiter);
    std::vector<zplus::json::Value> rows;
    if (input.empty()) return "[]";
    std::vector<zplus::json::Value> row;
    std::string field;
    enum class State { FieldStart, Unquoted, Quoted, QuoteClosed };
    State state = State::FieldStart;
    std::size_t line = 1;
    std::size_t column = 1;
    auto finishField = [&] {
        row.push_back(zplus::json::Value{field});
        field.clear();
        state = State::FieldStart;
    };
    auto finishRow = [&] {
        finishField();
        rows.push_back(zplus::json::Value{std::move(row)});
        row.clear();
    };
    for (std::size_t i = 0; i < input.size(); ++i) {
        const char ch = input[i];
        if (state == State::Quoted) {
            if (ch == '"') {
                if (i + 1 < input.size() && input[i + 1] == '"') {
                    field.push_back('"'); ++i; ++column;
                } else state = State::QuoteClosed;
            } else {
                field.push_back(ch);
                if (ch == '\n') { ++line; column = 0; }
            }
        } else if (state == State::QuoteClosed) {
            if (ch == delimiter) finishField();
            else if (ch == '\r' || ch == '\n') {
                if (ch == '\r' && i + 1 < input.size() && input[i + 1] == '\n') ++i;
                finishRow(); ++line; column = 0;
            } else {
                throw std::invalid_argument("CSV parse error at row " + std::to_string(line) +
                    ", column " + std::to_string(column) + ": expected delimiter or line ending after closing quote");
            }
        } else if (ch == delimiter) finishField();
        else if (ch == '\r' || ch == '\n') {
            if (ch == '\r' && i + 1 < input.size() && input[i + 1] == '\n') ++i;
            finishRow(); ++line; column = 0;
        } else if (ch == '"') {
            if (state != State::FieldStart) {
                throw std::invalid_argument("CSV parse error at row " + std::to_string(line) +
                    ", column " + std::to_string(column) + ": quote inside unquoted field");
            }
            state = State::Quoted;
        } else { field.push_back(ch); state = State::Unquoted; }
        ++column;
    }
    if (state == State::Quoted) {
        throw std::invalid_argument("CSV parse error at row " + std::to_string(line) +
            ", column " + std::to_string(column) + ": unterminated quoted field");
    }
    if (state != State::FieldStart || !row.empty() || (!input.empty() &&
        (input.back() == delimiter))) finishRow();
    return zplus::json::serialize(zplus::json::Value{std::move(rows)});
}

std::string csvSerialize(const std::string& rowsJson, char delimiter) {
    validateDelimiter(delimiter);
    const auto parsed = zplus::json::parse(rowsJson);
    const auto* rows = std::get_if<zplus::json::Value::Array>(&parsed.data);
    if (!rows) throw std::invalid_argument("CSV serialization expects a JSON array of rows");
    std::string output;
    for (std::size_t r = 0; r < rows->size(); ++r) {
        const auto* fields = std::get_if<zplus::json::Value::Array>(&(*rows)[r].data);
        if (!fields) throw std::invalid_argument("CSV row " + std::to_string(r + 1) + " must be an array");
        if (r) output += "\r\n";
        for (std::size_t c = 0; c < fields->size(); ++c) {
            if (c) output.push_back(delimiter);
            const auto* text = std::get_if<std::string>(&(*fields)[c].data);
            if (!text) throw std::invalid_argument("CSV fields must be JSON strings");
            const bool quote = text->find(delimiter) != std::string::npos ||
                text->find('"') != std::string::npos || text->find('\r') != std::string::npos ||
                text->find('\n') != std::string::npos || (!text->empty() &&
                (text->front() == ' ' || text->back() == ' '));
            if (quote) output.push_back('"');
            for (char ch : *text) { if (ch == '"') output.push_back('"'); output.push_back(ch); }
            if (quote) output.push_back('"');
        }
    }
    return output;
}

std::string csvParseWithHeaders(const std::string& input, char delimiter) {
    const auto parsed = zplus::json::parse(csvParse(input, delimiter));
    const auto* rows = std::get_if<zplus::json::Value::Array>(&parsed.data);
    zplus::json::Value::Array records;
    if (!rows || rows->empty()) return "[]";
    const auto* headers = std::get_if<zplus::json::Value::Array>(&rows->front().data);
    if (!headers) throw std::invalid_argument("CSV header row is invalid");
    std::vector<std::string> names;
    names.reserve(headers->size());
    for (const auto& value : *headers) {
        const auto* name = std::get_if<std::string>(&value.data);
        if (!name) throw std::invalid_argument("CSV headers must be strings");
        if (std::find(names.begin(), names.end(), *name) != names.end())
            throw std::invalid_argument("CSV header names must be unique");
        names.push_back(*name);
    }
    for (std::size_t rowIndex = 1; rowIndex < rows->size(); ++rowIndex) {
        const auto* fields = std::get_if<zplus::json::Value::Array>(&(*rows)[rowIndex].data);
        if (!fields || fields->size() != names.size())
            throw std::invalid_argument("CSV row " + std::to_string(rowIndex + 1) +
                " has a different field count than its header");
        zplus::json::Value::Object record;
        record.reserve(names.size());
        for (std::size_t column = 0; column < names.size(); ++column)
            record.emplace_back(names[column], (*fields)[column]);
        records.push_back(zplus::json::Value{std::move(record)});
    }
    return zplus::json::serialize(zplus::json::Value{std::move(records)});
}

std::string csvField(const std::string& recordJson, const std::string& name) {
    const auto record = zplus::json::parse(recordJson);
    const auto* object = std::get_if<zplus::json::Value::Object>(&record.data);
    if (!object) throw std::invalid_argument("CSV field lookup expects a JSON object");
    for (const auto& [key, value] : *object) {
        if (key == name) {
            const auto* text = std::get_if<std::string>(&value.data);
            if (!text) throw std::invalid_argument("CSV record field must be a string");
            return *text;
        }
    }
    throw std::out_of_range("CSV header field was not found: " + name);
}

std::size_t binaryLength(const std::string& hex) { return decodeHex(hex).size(); }

std::int64_t binaryReadInteger(const std::string& hex, std::int64_t offset,
        std::int64_t width, bool littleEndian, bool signedValue) {
    auto bytes = decodeHex(hex);
    if (offset < 0 || (width != 1 && width != 2 && width != 4 && width != 8) ||
        static_cast<std::uint64_t>(offset) > bytes.size() ||
        static_cast<std::uint64_t>(width) > bytes.size() - static_cast<std::size_t>(offset)) {
        throw std::out_of_range("binary read range is invalid or truncated");
    }
    std::uint64_t result = 0;
    for (std::int64_t i = 0; i < width; ++i) {
        const auto source = littleEndian ? i : width - 1 - i;
        result |= static_cast<std::uint64_t>(bytes[static_cast<std::size_t>(offset + source)]) << (i * 8);
    }
    if (signedValue && width < 8 && (result & (std::uint64_t{1} << (width * 8 - 1)))) {
        result |= (~std::uint64_t{0}) << (width * 8);
    }
    return static_cast<std::int64_t>(result);
}

std::string binaryWriteInteger(const std::string& hex, std::int64_t offset,
        std::int64_t width, std::int64_t value, bool littleEndian) {
    auto bytes = decodeHex(hex);
    if (offset < 0 || (width != 1 && width != 2 && width != 4 && width != 8) ||
        static_cast<std::uint64_t>(offset) > bytes.size() ||
        static_cast<std::uint64_t>(width) > bytes.size() - static_cast<std::size_t>(offset)) {
        throw std::out_of_range("binary write range is invalid");
    }
    std::uint64_t bits = static_cast<std::uint64_t>(value);
    if (width < 8) {
        const std::uint64_t mask = (std::uint64_t{1} << (width * 8)) - 1;
        if ((bits & ~mask) != 0 && value >= 0) throw std::out_of_range("integer does not fit requested binary width");
        bits &= mask;
    }
    for (std::int64_t i = 0; i < width; ++i) {
        const auto destination = littleEndian ? i : width - 1 - i;
        bytes[static_cast<std::size_t>(offset + destination)] = static_cast<std::uint8_t>(bits >> (i * 8));
    }
    return encodeHex(bytes);
}

std::string binarySlice(const std::string& hex, std::int64_t offset, std::int64_t length) {
    auto bytes = decodeHex(hex);
    if (offset < 0 || length < 0 || static_cast<std::uint64_t>(offset) > bytes.size() ||
        static_cast<std::uint64_t>(length) > bytes.size() - static_cast<std::size_t>(offset)) {
        throw std::out_of_range("binary slice range is invalid");
    }
    std::vector<std::uint8_t> result(bytes.begin() + offset, bytes.begin() + offset + length);
    return encodeHex(result);
}

std::string binaryAppend(const std::string& left, const std::string& right) {
    auto a = decodeHex(left); auto b = decodeHex(right);
    if (b.size() > a.max_size() - a.size()) throw std::length_error("binary buffer is too large");
    a.insert(a.end(), b.begin(), b.end());
    return encodeHex(a);
}

std::string binaryInsert(const std::string& hex, std::int64_t offset,
                         const std::string& inserted) {
    auto bytes = decodeHex(hex);
    auto insertedBytes = decodeHex(inserted);
    if (offset < 0 || static_cast<std::uint64_t>(offset) > bytes.size()) {
        throw std::out_of_range("binary insert offset is invalid");
    }
    if (insertedBytes.size() > bytes.max_size() - bytes.size()) {
        throw std::length_error("binary buffer is too large");
    }
    bytes.insert(bytes.begin() + static_cast<std::size_t>(offset),
                 insertedBytes.begin(), insertedBytes.end());
    return encodeHex(bytes);
}

std::string binaryRemove(const std::string& hex, std::int64_t offset,
                         std::int64_t length) {
    auto bytes = decodeHex(hex);
    if (offset < 0 || length < 0 ||
        static_cast<std::uint64_t>(offset) > bytes.size() ||
        static_cast<std::uint64_t>(length) > bytes.size() -
            static_cast<std::size_t>(offset)) {
        throw std::out_of_range("binary remove range is invalid");
    }
    const auto begin = bytes.begin() + static_cast<std::size_t>(offset);
    bytes.erase(begin, begin + static_cast<std::size_t>(length));
    return encodeHex(bytes);
}

std::string binaryCopy(const std::string& hex) {
    return encodeHex(decodeHex(hex));
}

std::int64_t binaryCompare(const std::string& left, const std::string& right) {
    const auto a = decodeHex(left);
    const auto b = decodeHex(right);
    if (a == b) return 0;
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()) ? -1 : 1;
}

std::string binaryToHex(const std::string& hex) {
    return encodeHex(decodeHex(hex));
}

std::string binaryFromHex(const std::string& text) {
    return encodeHex(decodeHex(text));
}

std::string binaryToBase64(const std::string& hex) {
    const auto bytes = decodeHex(hex);
    std::string raw(bytes.begin(), bytes.end());
    return zplus::encoding::base64Encode(raw);
}

std::string binaryFromBase64(const std::string& text) {
    const std::string raw = zplus::encoding::base64Decode(text);
    std::vector<std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(raw.data()),
        reinterpret_cast<const std::uint8_t*>(raw.data()) + raw.size());
    return encodeHex(bytes);
}

double binaryReadFloat(const std::string& hex, std::int64_t offset,
                       std::int64_t width, bool littleEndian) {
    if (width != 4 && width != 8) {
        throw std::out_of_range("floating-point width must be 4 or 8 bytes");
    }
    auto bytes = decodeHex(hex);
    if (offset < 0 || static_cast<std::uint64_t>(offset) > bytes.size() ||
        static_cast<std::uint64_t>(width) >
            bytes.size() - static_cast<std::size_t>(offset)) {
        throw std::out_of_range("binary floating-point read range is invalid or truncated");
    }
    if (width == 4) {
        std::uint32_t bits = 0;
        for (std::int64_t i = 0; i < width; ++i) {
            const std::uint8_t byte = bytes[static_cast<std::size_t>(offset + i)];
            if (littleEndian) {
                bits |= static_cast<std::uint32_t>(byte) << (i * 8);
            } else {
                bits = (bits << 8) | byte;
            }
        }
        float value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        return static_cast<double>(value);
    }
    std::uint64_t bits = 0;
    for (std::int64_t i = 0; i < width; ++i) {
        const std::uint8_t byte = bytes[static_cast<std::size_t>(offset + i)];
        if (littleEndian) {
            bits |= static_cast<std::uint64_t>(byte) << (i * 8);
        } else {
            bits = (bits << 8) | byte;
        }
    }
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::string binaryWriteFloat(const std::string& hex, std::int64_t offset,
                             std::int64_t width, double value,
                             bool littleEndian) {
    if (width != 4 && width != 8) {
        throw std::out_of_range("floating-point width must be 4 or 8 bytes");
    }
    auto bytes = decodeHex(hex);
    if (offset < 0 || static_cast<std::uint64_t>(offset) > bytes.size() ||
        static_cast<std::uint64_t>(width) >
            bytes.size() - static_cast<std::size_t>(offset)) {
        throw std::out_of_range("binary floating-point write range is invalid");
    }
    std::array<std::uint8_t, 8> ordered{};
    if (width == 4) {
        if (!std::isfinite(static_cast<float>(value)) &&
            std::isfinite(value)) {
            throw std::out_of_range("value does not fit a 32-bit float");
        }
        float floatValue = static_cast<float>(value);
        std::uint32_t bits = 0;
        std::memcpy(&bits, &floatValue, sizeof(bits));
        for (std::size_t i = 0; i < 4; ++i) {
            ordered[i] = littleEndian
                ? static_cast<std::uint8_t>(bits >> (i * 8))
                : static_cast<std::uint8_t>(bits >> ((3 - i) * 8));
        }
    } else {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        for (std::size_t i = 0; i < 8; ++i) {
            ordered[i] = littleEndian
                ? static_cast<std::uint8_t>(bits >> (i * 8))
                : static_cast<std::uint8_t>(bits >> ((7 - i) * 8));
        }
    }
    for (std::int64_t i = 0; i < width; ++i) {
        bytes[static_cast<std::size_t>(offset + i)] =
            ordered[static_cast<std::size_t>(i)];
    }
    return encodeHex(bytes);
}

} // namespace zplus::data
