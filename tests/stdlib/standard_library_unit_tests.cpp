#include "StandardLibrary.hpp"

#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void requireThrows(const std::function<void()>& operation, const char* message) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

void requireThrowsAny(const std::function<void()>& operation, const char* message) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

} // namespace

int main() {
    try {
        const std::string text = "\xc3\xa9\xd0\x96\xf0\x9f\x99\x82";
        require(zplus::stdlib::stringLength(text) == 3, "Unicode code-point length failed");
        require(zplus::stdlib::stringIndexOf(text, "Ж", false) == 1,
                "Unicode forward search index failed");
        require(zplus::stdlib::stringIndexOf(text, "Ж", true) == 1,
                "Unicode reverse search index failed");
        require(zplus::stdlib::stringIndexOf(text, "", false) == 0,
                "empty forward search index failed");
        require(zplus::stdlib::stringIndexOf(text, "", true) == 3,
                "empty reverse search index failed");
        require(zplus::stdlib::stringIndexOf(text, "missing", false) == -1,
                "missing search result failed");
        require(
            zplus::stdlib::substring(text, 1, 1) == "\xd0\x96",
            "Unicode substring failed");
        require(
            zplus::stdlib::stringUnary("reverse", text) ==
                "\xf0\x9f\x99\x82\xd0\x96\xc3\xa9",
            "Unicode reversal failed");
        require(
            zplus::stdlib::stringUnary("upper", "\xc3\xa9\xd0\xb6") ==
                "\xc3\x89\xd0\x96",
            "Unicode uppercase conversion failed");
        require(
            zplus::stdlib::stringUnary("lower", "\xc3\x89\xd0\x96") ==
                "\xc3\xa9\xd0\xb6",
            "Unicode lowercase conversion failed");
        require(
            zplus::stdlib::stringUnary("trim", "\xc2\xa0 \xc3\xa9 \xc2\xa0") ==
                "\xc3\xa9",
            "Unicode whitespace trimming failed");
        require(
            zplus::stdlib::stringBinary("contains", text, "\xd0\x96") == "true",
            "Unicode search failed");
        require(zplus::stdlib::stringByteLength(text) == 8, "UTF-8 byte length failed");
        require(zplus::stdlib::stringCodePointAt(text, 2) == 0x1f642,
                "supplementary code point decoding failed");
        require(zplus::stdlib::stringByteOffsetOf(text, 2) == 4,
                "code point to byte offset conversion failed");
        require(zplus::stdlib::stringFromCodePoint(0x1f642) == "🙂",
                "supplementary code point encoding failed");
        require(zplus::stdlib::stringIsAscii("ASCII 123") &&
                !zplus::stdlib::stringIsAscii("café") &&
                zplus::stdlib::stringToAscii("plain") == "plain",
                "ASCII validation or conversion failed");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringToAscii("café")); },
            "non-ASCII text was accepted by ASCII conversion");
        require(!zplus::stdlib::stringIsValidUtf8("\xed\xa0\x80"),
                "surrogate UTF-8 encoding was accepted");
        require(!zplus::stdlib::stringIsValidUtf8("\xf4\x90\x80\x80"),
                "out-of-range UTF-8 scalar was accepted");
        require(zplus::stdlib::stringSlice("aé🙂z", -2, -1) == "🙂",
                "negative code-point slicing failed");
        require(zplus::stdlib::stringCount("aaaaa", "aa") == 2,
                "non-overlapping match count failed");
        require(zplus::stdlib::stringCount("abc", "") == 4,
                "empty search count boundary failed");
        const std::string largeText = zplus::stdlib::repeat("🙂", 10000);
        require(zplus::stdlib::stringLength(largeText) == 10000 &&
                zplus::stdlib::stringByteLength(largeText) == 40000,
                "large supplementary-text iteration failed");
        require(zplus::stdlib::stringPad("é", 3, "🙂", true) == "🙂🙂é",
                "Unicode code-point padding failed");
        require(zplus::stdlib::stringInsert("a🙂b", 1, "é") == "aé🙂b",
                "code-point insertion failed");
        require(zplus::stdlib::stringRemove("a🙂éb", 1, 2) == "ab",
                "code-point removal failed");
        require(zplus::stdlib::stringCompare("é", "ж") < 0,
                "Unicode scalar ordering failed");
        require(zplus::stdlib::stringEqualsIgnoreCase("ÉCOLE", "école"),
                "Unicode case-insensitive equality failed");
        require(zplus::stdlib::stringIsWhitespace("\xe3\x80\x80\xc2\xa0"),
                "Unicode whitespace classification failed");
        require(zplus::stdlib::stringIsNumeric("123") &&
                zplus::stdlib::stringIsAlphabetic("abc") &&
                !zplus::stdlib::stringIsAlphabetic("a1"),
                "string classification failed");
        require(zplus::stdlib::stringUnary("trimStart", "  x  ") == "x  " &&
                zplus::stdlib::stringUnary("trimEnd", "  x  ") == "  x",
                "directional trimming failed");
        require(zplus::stdlib::stringRegexMatches("abc-123", "[a-z]+-[0-9]+"),
                "regular expression matching failed");
        require(zplus::stdlib::stringRegexFind("x42y", "[0-9]+") == "42",
                "regular expression search failed");
        require(zplus::stdlib::stringRegexGroup("name=ada", "name=(\\w+)", 1) == "ada",
                "regular expression capture group failed");
        require(zplus::stdlib::stringRegexReplace("a1a2", "[0-9]", "x", true) == "axax",
                "global regular expression replacement failed");
        require(zplus::stdlib::stringRegexReplace("a1a2", "[0-9]", "x", false) == "axa2",
                "single regular expression replacement failed");
        require(zplus::stdlib::stringHexEncode("café") == "636166c3a9" &&
                zplus::stdlib::stringHexDecode("636166c3a9") == "café",
                "hexadecimal UTF-8 round trip failed");
        require(zplus::stdlib::stringBase64Encode("hello") == "aGVsbG8=" &&
                zplus::stdlib::stringBase64Decode("aGVsbG8=") == "hello",
                "base64 text round trip failed");
        require(zplus::stdlib::stringUrlDecode(zplus::stdlib::stringUrlEncode("café tea")) == "café tea",
                "URL text round trip failed");
        const auto escaped = zplus::stdlib::stringJsonEscape("line\n\"quote\"");
        require(zplus::stdlib::stringJsonUnescape(escaped) == "line\n\"quote\"",
                "JSON string escaping round trip failed");
        require(zplus::stdlib::stringFormatNumber(3.14159, 2) == "3.14" &&
                zplus::stdlib::stringFormatInteger(255, 16) == "ff",
                "numeric formatting failed");
#ifdef _WIN32
        require(zplus::stdlib::stringIsAlphabetic("Ж") &&
                zplus::stdlib::stringIsNumeric("٣"),
                "Windows Unicode character classification failed");
        require(zplus::stdlib::stringNormalize("e\xcc\x81", "NFC") == "é",
                "NFC normalization failed");
        require(zplus::stdlib::stringNormalize("é", "NFD") == "e\xcc\x81",
                "NFD normalization failed");
        require(zplus::stdlib::stringNormalize("Ａ", "NFKC") == "A",
                "NFKC normalization failed");
        require(zplus::stdlib::stringNormalize("A", "NFKD") == "A",
                "NFKD normalization failed");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringNormalize("x", "bad")); },
            "unknown Unicode normalization form was accepted");
#endif
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringHexDecode("xyz")); },
            "malformed hexadecimal input was accepted");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringBase64Decode("ab$=")); },
            "malformed base64 input was accepted");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringBase64Decode("AA==")); },
            "binary NUL output was accepted as a Z+ text string");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringUrlDecode("%00")); },
            "URL decoded NUL was accepted as a Z+ text string");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringJsonUnescape("\"\\u0000\"")); },
            "JSON decoded NUL was accepted as a Z+ text string");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringRegexMatches("x", "[")); },
            "malformed regular expression was accepted");
        requireThrowsAny(
            [] { static_cast<void>(zplus::stdlib::stringCodePointAt("a", 1)); },
            "out-of-range code-point indexing was accepted");
        requireThrows(
            [] { static_cast<void>(zplus::stdlib::stringLength("\xc0\xaf")); },
            "overlong UTF-8 was accepted");
        requireThrows(
            [] { static_cast<void>(zplus::stdlib::substring("\xc3", 0, 1)); },
            "truncated UTF-8 was accepted");
        requireThrows(
            [] { static_cast<void>(zplus::stdlib::stringIndexOf("text", "\xc0\xaf", false)); },
            "invalid UTF-8 search text was accepted");
        std::cout << "Unicode standard-library tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
