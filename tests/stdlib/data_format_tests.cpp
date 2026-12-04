#include "Archive.hpp"
#include "Compression.hpp"
#include "DataFormats.hpp"
#include "Xml.hpp"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<class F> void throws(F&& f, const char* message) { try { f(); } catch (const std::exception&) { return; } throw std::runtime_error(message); }
}
int main() {
    try {
        const std::string csv = "name,note\r\n\"A, B\",\"line 1\nline 2\"\r\n\"quote \"\"yes\"\"\",🙂\r\nlast,\n";
        const auto parsed = zplus::data::csvParse(csv);
        require(parsed.find("A, B") != std::string::npos && parsed.find("line 1\\nline 2") != std::string::npos,
                "quoted CSV and multiline fields parse");
        require(zplus::data::csvField("{\"note\":\"🙂\"}", "note") == "🙂", "CSV header field access");
        const auto headers = zplus::data::csvParseWithHeaders(csv);
        require(headers.find("\"name\":\"A, B\"") != std::string::npos, "CSV headers map fields");
        const auto roundTrip = zplus::data::csvSerialize(parsed);
        require(zplus::data::csvParse(roundTrip) == parsed, "CSV parse/serialize round trip");
        require(zplus::data::csvParse("") == "[]", "empty CSV is empty rows");
        require(zplus::data::csvParse("a,\n") == "[[\"a\",\"\"]]", "trailing empty field");
        throws([] { zplus::data::csvParse("\"broken"); }, "unterminated CSV quote rejected");
        throws([] { zplus::data::csvParse("a\"b"); }, "quote in unquoted CSV field rejected");
        std::string large(2 * 1024 * 1024, 'x');
        require(zplus::data::csvParse(large).size() > large.size(), "large CSV input parsed");

        auto doc = zplus::xml::create("root");
        doc = zplus::xml::setAttribute(doc, "/root", "title", "A & B");
        doc = zplus::xml::appendElement(doc, "/root", "item", "<🙂>");
        require(zplus::xml::valid(doc) && zplus::xml::rootName(doc) == "root", "XML create and validation");
        require(zplus::xml::attribute(doc, "/root", "title") == "A & B", "XML escaped attribute round trip");
        require(zplus::xml::text(doc, "/root/item") == "<🙂>", "XML escaped text round trip");
        require(zplus::xml::children(doc, "/root") == "[\"item\"]", "XML child navigation");
        require(zplus::xml::findAll(doc, "item").find("item") != std::string::npos, "XML find by name");
        require(!zplus::xml::valid("<root>"), "malformed XML rejected");
        require(!zplus::xml::valid("<!DOCTYPE root [<!ENTITY x SYSTEM 'file:///C:/secret'>]><root>&x;</root>"),
                "XML DTD and external entities rejected");
        throws([] { zplus::xml::create("bad name"); }, "invalid XML element name rejected");

        const std::string binary = "0000000000000000";
        require(zplus::data::binaryLength(binary) == 8, "binary length");
        const auto little = zplus::data::binaryWriteInteger(binary, 0, 4, 0x12345678, true);
        require(little == "7856341200000000", "little endian binary write");
        require(zplus::data::binaryReadInteger(little, 0, 4, true, false) == 0x12345678,
                "little endian binary read");
        require(zplus::data::binaryReadInteger("fe", 0, 1, true, true) == -2, "signed binary read");
        require(zplus::data::binarySlice(little, 0, 4) == "78563412", "binary slice");
        require(zplus::data::binaryAppend("00", "ff") == "00ff", "binary append");
        require(zplus::data::binaryInsert("aabb", 1, "cc") == "aaccbb", "binary insert");
        require(zplus::data::binaryRemove("aabbcc", 1, 1) == "aacc", "binary remove");
        require(zplus::data::binaryCopy("0102") == "0102", "binary copy");
        require(zplus::data::binaryCompare("00", "ff") == -1, "binary compare");
        require(zplus::data::binaryToBase64("48656c6c6f") == "SGVsbG8=", "binary Base64 encode");
        require(zplus::data::binaryFromBase64("SGVsbG8=") == "48656c6c6f", "binary Base64 decode");
        const auto float64 = zplus::data::binaryWriteFloat("0000000000000000", 0, 8,
                                                          1.25, true);
        require(float64 == "000000000000f43f", "little endian double write");
        require(zplus::data::binaryReadFloat(float64, 0, 8, true) == 1.25,
                "little endian double read");
        const auto float32 = zplus::data::binaryWriteFloat("00000000", 0, 4,
                                                          1.5, false);
        require(float32 == "3fc00000", "big endian float write");
        require(zplus::data::binaryReadFloat(float32, 0, 4, false) == 1.5,
                "big endian float read");
        throws([] { zplus::data::binaryReadInteger("00", 0, 2, true, false); }, "truncated binary read rejected");
        throws([] { zplus::data::binaryLength("0g"); }, "invalid hex rejected");

        for (const std::string format : {"deflate", "zlib", "gzip"}) {
            auto packed = zplus::compression::compressHex("48656c6c6f207a6c6962", format, 6);
            require(zplus::compression::decompressHex(packed, format, 1024) == "48656c6c6f207a6c6962",
                    "compression round trip");
            require(zplus::compression::decompressHex(zplus::compression::compressHex("", format, 1), format, 0).empty(),
                    "empty compression round trip");
            throws([&] { zplus::compression::decompressHex(packed, format, 1); }, "decompression limit enforced");
        }
        throws([] { zplus::compression::decompressHex("00", "gzip", 100); }, "corrupt compression stream rejected");

        const auto temp = fs::temp_directory_path() / "zplus-data-module-tests";
        std::error_code ec; fs::remove_all(temp, ec); fs::create_directories(temp);
        const auto zip = temp / "test.zip";
        zplus::archive::add(zip.string(), "folder/🙂.txt", "6869", false);
        require(zplus::archive::read(zip.string(), "folder/🙂.txt", 16) == "6869", "ZIP add/read Unicode entry");
        require(zplus::archive::list(zip.string()).find("🙂.txt") != std::string::npos, "ZIP list");
        throws([&] { zplus::archive::add(zip.string(), "folder/🙂.txt", "00", false); }, "ZIP overwrite requires opt-in");
        throws([&] { zplus::archive::read(zip.string(), "../escape", 16); }, "ZIP traversal name rejected");
        const auto output = temp / "out";
        zplus::archive::extract(zip.string(), output.string(), "folder/🙂.txt", false, 16);
        std::ifstream file(output / "folder" / "🙂.txt", std::ios::binary);
        std::string contents((std::istreambuf_iterator<char>(file)), {});
        require(contents == "hi", "ZIP extraction content");
        throws([&] { zplus::archive::extract(zip.string(), output.string(), "folder/🙂.txt", false, 16); },
               "ZIP extraction does not overwrite by default");
        require(zplus::archive::remove(zip.string(), "folder/🙂.txt"), "ZIP entry removal");
        require(!zplus::archive::remove(zip.string(), "folder/🙂.txt"), "ZIP remove absent entry returns false");
        std::ofstream(temp / "broken.zip", std::ios::binary) << "not a zip";
        throws([&] { zplus::archive::list((temp / "broken.zip").string()); }, "malformed ZIP rejected");
        fs::remove_all(temp, ec);
        std::cout << "CSV, XML, binary, compression, and archive tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
