#include "Linker.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#if defined(__linux__)
#include <sys/wait.h>
#endif
#if defined(_WIN32)
#include <windows.h>
#endif

namespace zplus::backend::native {
namespace {

std::uint16_t readLittle16(const std::vector<unsigned char>& bytes,
                           std::size_t offset) {
    if (offset + 2 > bytes.size()) return 0;
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(bytes[offset]) |
        (static_cast<std::uint16_t>(bytes[offset + 1]) << 8));
}

std::uint32_t readLittle32(const std::vector<unsigned char>& bytes,
                           std::size_t offset) {
    if (offset + 4 > bytes.size()) return 0;
    return static_cast<std::uint32_t>(bytes[offset]) |
        (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

struct AbiFieldMetadata {
    std::string name;
    std::string type;
    std::size_t offset = 0;
    std::size_t size = 0;
    std::size_t align = 0;
};

struct AbiStructMetadata {
    std::string name;
    std::string externalName;
    std::size_t size = 0;
    std::size_t align = 0;
    bool packed = false;
    std::size_t explicitAlignment = 0;
    std::vector<AbiFieldMetadata> fields;
};

struct AbiFunctionMetadata {
    std::string name;
    std::string externalName;
    bool external = false;
    std::string callingConvention;
    std::string returnType;
    std::vector<std::string> parameters;
};

struct AbiObjectMetadata {
    std::vector<AbiStructMetadata> structs;
    std::vector<AbiFunctionMetadata> functions;
};

std::unordered_map<std::string, std::string> metadataFields(
    const std::string& line
) {
    std::unordered_map<std::string, std::string> fields;
    std::istringstream input(line);
    std::string kind;
    input >> kind;
    std::string token;
    while (input >> token) {
        const std::size_t equals = token.find('=');
        if (equals == std::string::npos || equals == 0) continue;
        fields[token.substr(0, equals)] = token.substr(equals + 1);
    }
    return fields;
}

bool parseSizeField(const std::unordered_map<std::string, std::string>& fields,
                    const std::string& name,
                    std::size_t& value) {
    const auto found = fields.find(name);
    if (found == fields.end() || found->second.empty()) return false;
    char* end = nullptr;
    unsigned long long parsed = std::strtoull(found->second.c_str(), &end, 10);
    if (!end || *end != '\0') return false;
    value = static_cast<std::size_t>(parsed);
    return value == parsed;
}

std::vector<std::string> splitParameters(const std::string& value) {
    std::vector<std::string> result;
    if (value.empty() || value == "-") return result;
    std::size_t begin = 0;
    while (begin <= value.size()) {
        const std::size_t comma = value.find(',', begin);
        result.push_back(value.substr(begin,
                                      comma == std::string::npos
                                          ? std::string::npos
                                          : comma - begin));
        if (comma == std::string::npos) break;
        begin = comma + 1;
    }
    return result;
}

bool parseAbiMetadata(const std::string& objectName,
                      const std::string& text,
                      AbiObjectMetadata& metadata,
                      std::string& diagnostic) {
    std::istringstream input(text);
    std::string line;
    if (!std::getline(input, line) ||
        line != "ZPABI1") {
        diagnostic = "unsupported or malformed .zpabi metadata in '" +
            objectName + "'";
        return false;
    }
    std::unordered_map<std::string, std::size_t> structByName;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::istringstream lineInput(line);
        std::string kind;
        lineInput >> kind;
        const auto fields = metadataFields(line);
        if (kind == "STRUCT") {
            const auto name = fields.find("name");
            if (name == fields.end() || name->second.empty()) {
                diagnostic = "malformed STRUCT entry in '" + objectName +
                    "': missing name";
                return false;
            }
            AbiStructMetadata structure;
            structure.name = name->second;
            const auto external = fields.find("external");
            structure.externalName =
                external == fields.end() || external->second == "-"
                    ? ""
                    : external->second;
            if (!parseSizeField(fields, "size", structure.size) ||
                !parseSizeField(fields, "align", structure.align)) {
                diagnostic = "malformed STRUCT entry in '" + objectName +
                    "': invalid size or align";
                return false;
            }
            const auto packed = fields.find("packed");
            if (packed == fields.end() ||
                (packed->second != "0" && packed->second != "1")) {
                diagnostic = "malformed STRUCT entry in '" + objectName +
                    "': invalid packed flag";
                return false;
            }
            structure.packed = packed->second == "1";
            if (!parseSizeField(fields, "explicit", structure.explicitAlignment)) {
                diagnostic = "malformed STRUCT entry in '" + objectName +
                    "': invalid explicit alignment";
                return false;
            }
            if (structByName.find(structure.name) != structByName.end()) {
                diagnostic = "duplicate STRUCT '" + structure.name +
                    "' in '" + objectName + "'";
                return false;
            }
            metadata.structs.push_back(std::move(structure));
            structByName[metadata.structs.back().name] =
                metadata.structs.size() - 1;
        } else if (kind == "FIELD") {
            const auto structName = fields.find("struct");
            const auto fieldName = fields.find("name");
            const auto typeName = fields.find("type");
            if (structName == fields.end() ||
                fieldName == fields.end() ||
                typeName == fields.end()) {
                diagnostic = "malformed FIELD entry in '" + objectName + "'";
                return false;
            }
            const auto target = structByName.find(structName->second);
            if (target == structByName.end()) {
                diagnostic = "FIELD entry references unknown struct '" +
                    structName->second + "' in '" + objectName + "'";
                return false;
            }
            AbiFieldMetadata field;
            field.name = fieldName->second;
            field.type = typeName->second;
            if (!parseSizeField(fields, "offset", field.offset) ||
                !parseSizeField(fields, "size", field.size) ||
                !parseSizeField(fields, "align", field.align)) {
                diagnostic = "malformed FIELD entry in '" + objectName +
                    "': invalid offset, size or align";
                return false;
            }
            metadata.structs[target->second].fields.push_back(std::move(field));
        } else if (kind == "FUNCTION") {
            const auto name = fields.find("name");
            const auto external = fields.find("external");
            const auto calling = fields.find("calling");
            const auto result = fields.find("return");
            const auto parameters = fields.find("params");
            if (name == fields.end() ||
                external == fields.end() ||
                calling == fields.end() ||
                result == fields.end() ||
                parameters == fields.end()) {
                diagnostic = "malformed FUNCTION entry in '" + objectName + "'";
                return false;
            }
            if (external->second != "0" && external->second != "1") {
                diagnostic = "malformed FUNCTION entry in '" + objectName +
                    "': invalid external flag";
                return false;
            }
            AbiFunctionMetadata function;
            function.name = name->second;
            const auto externalName = fields.find("external_name");
            function.externalName =
                externalName == fields.end() ||
                        externalName->second == "-"
                    ? ""
                    : externalName->second;
            function.external = external->second == "1";
            function.callingConvention = calling->second;
            if (function.callingConvention != "target" &&
                function.callingConvention != "microsoft" &&
                function.callingConvention != "systemv") {
                diagnostic = "unsupported calling convention '" +
                    function.callingConvention + "' in '" + objectName + "'";
                return false;
            }
            function.returnType = result->second;
            function.parameters = splitParameters(parameters->second);
            metadata.functions.push_back(std::move(function));
        } else {
            diagnostic = "unsupported .zpabi entry '" + kind +
                "' in '" + objectName + "'";
            return false;
        }
    }
    return true;
}

bool readCoffZpAbi(const std::filesystem::path& objectPath,
                   AbiObjectMetadata& metadata,
                   std::string& diagnostic);

bool validateCrossObjectAbi(const std::vector<std::filesystem::path>& objects,
                            std::string& diagnostic) {
    std::unordered_map<std::string, AbiStructMetadata> structs;
    std::unordered_map<std::string, AbiStructMetadata> externalStructs;
    std::unordered_map<std::string, AbiFunctionMetadata> exports;
    std::unordered_map<std::string, AbiFunctionMetadata> imports;
    for (const auto& object : objects) {
        if (object.extension() != ".obj" && object.extension() != ".OBJ") {
            continue;
        }
        AbiObjectMetadata metadata;
        if (!readCoffZpAbi(object, metadata, diagnostic)) return false;
        for (const auto& structure : metadata.structs) {
            const auto found = structs.find(structure.name);
            if (found != structs.end()) {
                if (found->second.size != structure.size ||
                    found->second.align != structure.align ||
                    found->second.packed != structure.packed ||
                    found->second.explicitAlignment !=
                        structure.explicitAlignment ||
                    found->second.fields.size() != structure.fields.size()) {
                    diagnostic = "conflicting struct layout '" +
                        structure.name + "' across objects";
                    return false;
                }
                for (std::size_t index = 0;
                     index < found->second.fields.size(); ++index) {
                    const auto& left = found->second.fields[index];
                    const auto& right = structure.fields[index];
                    if (left.name != right.name ||
                        left.type != right.type ||
                        left.offset != right.offset ||
                        left.size != right.size ||
                        left.align != right.align) {
                        diagnostic = "conflicting field layout '" +
                            structure.name + "." + right.name +
                            "' across objects";
                        return false;
                    }
                }
            } else {
                structs.emplace(structure.name, structure);
            }
            if (!structure.externalName.empty()) {
                const auto external = externalStructs.find(structure.externalName);
                if (external != externalStructs.end()) {
                    if (external->second.size != structure.size ||
                        external->second.align != structure.align ||
                        external->second.fields.size() !=
                            structure.fields.size()) {
                        diagnostic = "conflicting external struct layout '" +
                            structure.externalName + "' across objects";
                        return false;
                    }
                } else {
                    externalStructs.emplace(structure.externalName, structure);
                }
            }
        }
        for (const auto& function : metadata.functions) {
            const std::string symbol =
                !function.externalName.empty()
                    ? function.externalName
                    : function.name;
            if (function.external) {
                const auto found = imports.find(symbol);
                if (found != imports.end()) {
                    if (found->second.callingConvention !=
                            function.callingConvention ||
                        found->second.returnType != function.returnType ||
                        found->second.parameters != function.parameters) {
                        diagnostic = "conflicting imported function signature '" +
                            symbol + "' across objects";
                        return false;
                    }
                } else {
                    imports.emplace(symbol, function);
                }
            } else {
                const auto found = exports.find(symbol);
                if (found != exports.end()) {
                    diagnostic = "duplicate exported function symbol '" +
                        symbol + "' across objects";
                    return false;
                }
                exports.emplace(symbol, function);
            }
        }
    }
    for (const auto& [symbol, imported] : imports) {
        const auto exported = exports.find(symbol);
        if (exported == exports.end()) continue;
        if (imported.callingConvention != exported->second.callingConvention ||
            imported.returnType != exported->second.returnType ||
            imported.parameters != exported->second.parameters) {
            diagnostic = "import/export signature mismatch for '" +
                symbol + "'";
            return false;
        }
    }
    return true;
}

bool readCoffZpAbi(const std::filesystem::path& objectPath,
                   AbiObjectMetadata& metadata,
                   std::string& diagnostic) {
    std::ifstream input(objectPath, std::ios::binary);
    if (!input) return true;
    std::vector<unsigned char> bytes(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
    if (bytes.size() < 20) return true;
    const std::uint16_t machine = readLittle16(bytes, 0);
    if (machine != 0x8664) return true;
    const std::uint16_t sectionCount = readLittle16(bytes, 2);
    const std::uint16_t optionalHeaderSize = readLittle16(bytes, 16);
    const std::size_t sectionTable = 20 + optionalHeaderSize;
    for (std::uint16_t index = 0; index < sectionCount; ++index) {
        const std::size_t header = sectionTable + index * 40;
        if (header + 40 > bytes.size()) {
            diagnostic = "malformed COFF section table in '" +
                objectPath.string() + "'";
            return false;
        }
        std::string name(reinterpret_cast<const char*>(bytes.data() + header), 8);
        const std::size_t nul = name.find('\0');
        if (nul != std::string::npos) name.resize(nul);
        if (name != ".zpabi") continue;
        const std::uint32_t rawSize = readLittle32(bytes, header + 16);
        const std::uint32_t rawOffset = readLittle32(bytes, header + 20);
        if (rawOffset > bytes.size() ||
            rawSize > bytes.size() - rawOffset) {
            diagnostic = "malformed .zpabi section in '" +
                objectPath.string() + "'";
            return false;
        }
        std::string text(
            reinterpret_cast<const char*>(bytes.data() + rawOffset),
            rawSize);
        if (!text.empty() && text.back() == '\0') text.pop_back();
        return parseAbiMetadata(objectPath.string(), text,
                                metadata, diagnostic);
    }
    return true;
}

bool isElf64X64Executable(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::array<unsigned char, 20> header{};
    if (!input.read(
            reinterpret_cast<char*>(header.data()),
            static_cast<std::streamsize>(header.size()))) {
        return false;
    }
    return header[0] == 0x7F && header[1] == 'E' &&
        header[2] == 'L' && header[3] == 'F' &&
        header[4] == 2 && header[5] == 1 &&
        header[18] == 62 && header[19] == 0;
}

void validateFreestandingOutput(
    LinkResult& result,
    const std::filesystem::path& output
) {
    if (result.exitCode == 0 && !isElf64X64Executable(output)) {
        result.exitCode = 1;
        if (!result.diagnostics.empty()) result.diagnostics += '\n';
        result.diagnostics +=
            "selected linker did not produce an ELF64 x86-64 executable";
    }
}

#if defined(_WIN32)
std::string quoteWindowsArgument(const std::string& argument) {
    std::string quoted{"\""};
    std::size_t backslashes = 0;
    for (const char character : argument) {
        if (character == '\\') {
            ++backslashes;
        } else if (character == '"') {
            quoted.append(backslashes * 2 + 1, '\\');
            quoted += '"';
            backslashes = 0;
        } else {
            quoted.append(backslashes, '\\');
            quoted += character;
            backslashes = 0;
        }
    }
    quoted.append(backslashes * 2, '\\');
    quoted += '"';
    return quoted;
}

std::string findWindowsExecutable(const std::string& executable) {
    const DWORD required = SearchPathA(
        nullptr, executable.c_str(), nullptr, 0, nullptr, nullptr);
    if (required == 0) {
        return {};
    }
    std::string path(required, '\0');
    const DWORD copied = SearchPathA(
        nullptr, executable.c_str(), nullptr, required, path.data(), nullptr);
    if (copied == 0 || copied >= required) {
        return {};
    }
    path.resize(copied);
    return path;
}
#endif

#if defined(__linux__)
std::string shellQuote(const std::string& value) {
    std::string quoted("'");
    for (const char character : value) {
        if (character == '\'') quoted += "'\\''";
        else quoted.push_back(character);
    }
    quoted.push_back('\'');
    return quoted;
}

std::string linuxInterpreter() {
    constexpr std::array candidates{
        "/lib64/ld-linux-x86-64.so.2",
        "/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2",
        "/usr/lib64/ld-linux-x86-64.so.2",
        "/lib/ld-linux-x86-64.so.2",
        "/lib/ld-musl-x86_64.so.1",
        "/lib/x86_64-linux-musl/libc.so",
    };
    for (const char* candidate : candidates) {
        std::error_code error;
        if (std::filesystem::is_regular_file(candidate, error) && !error) {
            return candidate;
        }
    }
    throw std::runtime_error(
        "no supported x86-64 Linux dynamic loader was found for shared libraries");
}
#endif

} // namespace

LinkResult linkNativeObjects(const LinkRequest& request) {
    LinkResult result;
    if (request.objects.empty()) {
        result.exitCode = 1;
        result.diagnostics = "linking requires at least one object file";
        return result;
    }
    for (const std::filesystem::path& object : request.objects) {
        if (!std::filesystem::is_regular_file(object)) {
            result.exitCode = 1;
            result.diagnostics =
                "linker object file not found: " +
                object.string();
            return result;
        }
    }
    if (request.target.operatingSystem ==
        OperatingSystem::Windows) {
        std::string abiDiagnostic;
        if (!validateCrossObjectAbi(request.objects, abiDiagnostic)) {
            result.exitCode = 1;
            result.diagnostics = abiDiagnostic;
            return result;
        }
    }
    for (const std::filesystem::path& library : request.libraries) {
        if (!std::filesystem::is_regular_file(library)) {
            result.exitCode = 1;
            result.diagnostics = "linker library file not found: " + library.string();
            return result;
        }
    }
    for (const std::filesystem::path& searchPath : request.librarySearchPaths) {
        if (!std::filesystem::is_directory(searchPath)) {
            result.exitCode = 1;
            result.diagnostics =
                "linker library search directory not found: " + searchPath.string();
            return result;
        }
    }
    if (!request.linkerScript.empty() &&
        !std::filesystem::is_regular_file(request.linkerScript)) {
        result.exitCode = 1;
        result.diagnostics =
            "linker script not found: " + request.linkerScript.string();
        return result;
    }

    std::string command;
    std::string captured;
#if defined(_WIN32)
    if (request.freestanding) {
        std::vector<std::string> candidates;
        if (request.linker.empty()) {
            candidates = {"ld.lld.exe"};
        } else if (request.linker == "lld") {
            candidates = {"ld.lld.exe"};
        } else if (request.linker == "gnu") {
            candidates = {"ld.exe"};
        } else {
            candidates = {request.linker};
        }

        std::string linker;
        for (const std::string& candidate : candidates) {
            if (std::filesystem::is_regular_file(candidate)) {
                linker = std::filesystem::absolute(candidate).string();
                break;
            }
            linker = findWindowsExecutable(candidate);
            if (!linker.empty()) {
                break;
            }
        }
        if (linker.empty()) {
            result.exitCode = 1;
            result.diagnostics =
                "freestanding ELF linker not found; select ld.lld or GNU ld "
                "with --linker or add it to PATH";
            return result;
        }

        const std::string entry =
            request.entrySymbol.empty() ? "__zplus_entry" : request.entrySymbol;

        std::vector<std::string> arguments{
            "-e", entry, "-nostdlib", "-static", "-no-pie", "-o",
            request.output.string()};
        if (!request.linkerScript.empty()) {
            arguments.emplace_back("-T");
            arguments.push_back(request.linkerScript.string());
        }
        for (const std::string& argument : request.linkerArguments) {
            arguments.push_back(argument);
        }
        for (const std::filesystem::path& searchPath : request.librarySearchPaths) {
            arguments.push_back("-L" + searchPath.string());
        }
        for (const std::filesystem::path& object : request.objects) {
            arguments.push_back(std::filesystem::absolute(object).string());
        }
        for (const std::filesystem::path& library : request.libraries) {
            arguments.push_back(library.string());
        }

        std::string commandLine = quoteWindowsArgument(linker);
        for (const std::string& argument : arguments) {
            commandLine += " ";
            commandLine += quoteWindowsArgument(argument);
        }

        HANDLE readPipe = nullptr;
        HANDLE writePipe = nullptr;
        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;
        if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
            result.exitCode = 1;
            result.diagnostics = "failed to create linker output pipe";
            return result;
        }
        if (!SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0)) {
            CloseHandle(readPipe);
            CloseHandle(writePipe);
            result.exitCode = 1;
            result.diagnostics = "failed to configure linker output pipe";
            return result;
        }

        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = writePipe;
        startup.hStdError = writePipe;
        PROCESS_INFORMATION process{};
        const BOOL created = CreateProcessA(
            linker.c_str(),
            commandLine.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &startup,
            &process);
        CloseHandle(writePipe);
        if (!created) {
            CloseHandle(readPipe);
            result.exitCode = 1;
            result.diagnostics =
                "failed to start freestanding ELF linker '" + linker + "'";
            return result;
        }

        std::array<char, 4096> buffer{};
        DWORD bytesRead = 0;
        while (ReadFile(readPipe, buffer.data(),
                        static_cast<DWORD>(buffer.size()), &bytesRead, nullptr) &&
               bytesRead != 0) {
            captured.append(buffer.data(), bytesRead);
        }
        CloseHandle(readPipe);
        WaitForSingleObject(process.hProcess, INFINITE);
        DWORD exitCode = 1;
        GetExitCodeProcess(process.hProcess, &exitCode);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        result.exitCode = static_cast<int>(exitCode);
        result.diagnostics = captured;
        validateFreestandingOutput(result, request.output);
        return result;
    } else {
    const char* candidates[] = {
        "lld-link.exe",
        "link.exe",
    };
    const char* linker = nullptr;
    for (const char* candidate : candidates) {
        std::string probe =
            std::string(candidate) + " /? >nul 2>&1";
        if (std::system(probe.c_str()) == 0) {
            linker = candidate;
            break;
        }
    }
    if (!linker) {
        result.exitCode = 1;
        result.diagnostics =
            "native linker not found (expected lld-link.exe or link.exe)";
        return result;
    }
    command = std::string(linker) +
        " /nologo /entry:main /subsystem:console "
        "/out:" + request.output.string();
    }
#elif defined(__linux__)
    const std::string linker = request.linker.empty() || request.linker == "gnu"
        ? "ld"
        : request.linker == "lld" ? "ld.lld" : request.linker;
    const std::string entry =
        request.entrySymbol.empty() ? "__zplus_entry" : request.entrySymbol;
    command = shellQuote(linker) +
        " -e " + shellQuote(entry) +
        " -o " + shellQuote(request.output.string());
    if (request.freestanding) {
        command += " -nostdlib -static -no-pie";
    } else if (request.staticLink) {
        command += " -static";
    }
    if (!request.linkerScript.empty()) {
        command += " -T " + shellQuote(request.linkerScript.string());
    }
    for (const std::string& argument : request.linkerArguments) {
        command += " " + shellQuote(argument);
    }
    for (const std::filesystem::path& searchPath : request.librarySearchPaths) {
        command += " -L " + shellQuote(searchPath.string());
    }
    if (!request.libraries.empty()) {
        command += " --dynamic-linker " + shellQuote(linuxInterpreter()) +
            " -rpath '$ORIGIN'";
    }
#else
    result.exitCode = 1;
    result.diagnostics = "native linking is unsupported on this host";
    return result;
#endif

    for (const std::filesystem::path& object : request.objects) {
        command += " ";
#if defined(__linux__)
        command += shellQuote(std::filesystem::absolute(object).string());
#else
        command += std::filesystem::absolute(object).string();
#endif
    }
    for (const std::filesystem::path& library : request.libraries) {
        command += " ";
#if defined(__linux__)
        command += shellQuote(library.string());
#else
        command += library.string();
#endif
    }
#if defined(__linux__)
    command += " 2>&1";
#endif

    std::array<char, 4096> buffer{};
#if defined(_WIN32)
    FILE* pipe = _popen(command.c_str(), "r");
#else
    FILE* pipe = popen(command.c_str(), "r");
#endif
    if (!pipe) {
        result.exitCode = 1;
        result.diagnostics =
            "failed to start native linker";
        return result;
    }
    while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe)) {
        captured.append(buffer.data());
    }
#if defined(_WIN32)
    result.exitCode = _pclose(pipe);
#else
    const int processStatus = pclose(pipe);
    if (WIFEXITED(processStatus)) {
        result.exitCode = WEXITSTATUS(processStatus);
    } else {
        result.exitCode = 1;
        if (captured.empty()) captured = "linker terminated without an exit status";
    }
#endif
    result.diagnostics = captured;
    if (request.freestanding) {
        validateFreestandingOutput(result, request.output);
    }
    return result;
}

} // namespace zplus::backend::native
