#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zplus::stdlib {

double mathUnary(const std::string& operation, double value);
double mathBinary(const std::string& operation, double left, double right);
double mathConstant(const std::string& name);

std::string stringUnary(const std::string& operation, const std::string& value);
std::string stringBinary(
    const std::string& operation,
    const std::string& value,
    const std::string& other
);
std::string stringReplace(
    const std::string& value,
    const std::string& search,
    const std::string& replacement
);
std::string stringJoin(
    const std::vector<std::string>& values,
    const std::string& separator
);
std::int64_t stringLength(const std::string& value);
std::int64_t stringByteLength(const std::string& value);
bool stringIsValidUtf8(const std::string& value) noexcept;
std::int64_t stringByteOffsetOf(const std::string& value, std::int64_t codePointIndex);
std::int64_t stringCodePointAt(const std::string& value, std::int64_t codePointIndex);
std::string stringFromCodePoint(std::int64_t codePoint);
bool stringIsAscii(const std::string& value);
std::string stringToAscii(const std::string& value);
std::int64_t stringIndexOf(
    const std::string& value,
    const std::string& search,
    bool fromEnd
);
std::string substring(
    const std::string& value,
    std::int64_t start,
    std::int64_t length
);
std::string repeat(const std::string& value, std::int64_t count);
std::string stringSlice(
    const std::string& value,
    std::int64_t start,
    std::int64_t end
);
std::int64_t stringCount(const std::string& value, const std::string& search);
std::string stringPad(
    const std::string& value,
    std::int64_t targetLength,
    const std::string& padding,
    bool atStart
);
std::string stringInsert(
    const std::string& value,
    std::int64_t codePointIndex,
    const std::string& insertion
);
std::string stringRemove(
    const std::string& value,
    std::int64_t codePointIndex,
    std::int64_t count
);
std::int64_t stringCompare(const std::string& left, const std::string& right);
bool stringEqualsIgnoreCase(const std::string& left, const std::string& right);
bool stringIsWhitespace(const std::string& value);
bool stringIsNumeric(const std::string& value);
bool stringIsAlphabetic(const std::string& value);
std::string stringNormalize(const std::string& value, const std::string& form);
std::string stringRegexReplace(
    const std::string& value,
    const std::string& pattern,
    const std::string& replacement,
    bool replaceAll
);
bool stringRegexMatches(const std::string& value, const std::string& pattern);
std::string stringRegexFind(const std::string& value, const std::string& pattern);
std::string stringRegexGroup(
    const std::string& value,
    const std::string& pattern,
    std::int64_t groupIndex
);
std::string stringHexEncode(const std::string& value);
std::string stringHexDecode(const std::string& value);
std::string stringBase64Encode(const std::string& value);
std::string stringBase64Decode(const std::string& value);
std::string stringUrlEncode(const std::string& value);
std::string stringUrlDecode(const std::string& value);
std::string stringJsonUnescape(const std::string& value);
std::string stringJsonEscape(const std::string& value);
std::string stringFormatNumber(double value, std::int64_t precision);
std::string stringFormatInteger(std::int64_t value, std::int64_t base);
std::vector<std::string> split(
    const std::string& value,
    const std::string& delimiter
);

std::string pathUnary(const std::string& operation, const std::string& path);
std::string pathJoin(const std::string& left, const std::string& right);

std::string fileRead(const std::string& path);
std::vector<std::string> fileReadLines(const std::string& path);
void fileWrite(const std::string& path, const std::string& contents, bool append);
void fileWriteLines(
    const std::string& path,
    const std::vector<std::string>& lines
);
bool fileExists(const std::string& path);
bool fileDelete(const std::string& path);
bool fileCreateDirectory(const std::string& path);
std::vector<std::string> fileListDirectory(const std::string& path);
std::int64_t fileSize(const std::string& path);
bool fileIsDirectory(const std::string& path);

std::string environmentGet(const std::string& name);
void environmentSet(const std::string& name, const std::string& value);
bool environmentExists(const std::string& name);
std::string homeDirectory();
std::string currentDirectory();

double timeNow();
double timeMonotonic();
double timeElapsedSince(double startTimestamp);
std::string timeFormat(double timestamp, const std::string& format);
double timeParse(const std::string& value, const std::string& format);
double timePart(const std::string& part, double timestamp);
void timeSleep(std::int64_t milliseconds);

std::int64_t randomInteger(std::int64_t minimum, std::int64_t maximum);
double randomNumber(double minimum, double maximum);
bool randomBoolean();
void randomSeed(std::uint64_t seed);

void setProcessArguments(std::vector<std::string> arguments);
const std::vector<std::string>& processArguments();

void logWrite(const std::string& level, const std::string& message);
void logSetLevel(const std::string& level);
void logSetOutput(const std::string& path);

} // namespace zplus::stdlib
