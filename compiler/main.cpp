
#include "Diagnostic.hpp"
#include "lexer/Lexer.hpp"
#include "parser/Parser.hpp"
#include "ModuleLoader.hpp"
#include "semantic/Analyzer.hpp"
#include "ir/IR.hpp"
#include "ir/IRVerifier.hpp"
#include "backend/native/NativeCodeGenerator.hpp"
#include "backend/native/Linker.hpp"
#include "../runtime/Runtime.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <exception>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif


namespace zplus {

#ifndef ZPLUS_VERSION
#define ZPLUS_VERSION "unknown"
#endif

constexpr const char* VERSION = ZPLUS_VERSION;
constexpr const char* COMPILER_NAME = "Z+ Compiler";
constexpr const char* EXECUTABLE_NAME = "zp";

}


namespace {

bool diagnosticsJson = false;

std::filesystem::path pathFromUtf8(const std::string& value) {
    std::u8string encoded;
    encoded.reserve(value.size());
    for (const unsigned char character : value) {
        encoded.push_back(static_cast<char8_t>(character));
    }
    return std::filesystem::path(encoded);
}

std::string pathToUtf8(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}

std::string jsonEscape(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const unsigned char character : value) {
        switch (character) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\b': escaped += "\\b"; break;
            case '\f': escaped += "\\f"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (character < 0x20) {
                    constexpr char hex[] = "0123456789abcdef";
                    escaped += "\\u00";
                    escaped += hex[(character >> 4) & 0x0F];
                    escaped += hex[character & 0x0F];
                } else {
                    escaped += static_cast<char>(character);
                }
        }
    }
    return escaped;
}

std::string expandTabs(const std::string& line) {
    std::string expanded;
    std::size_t column = 0;
    for (const char character : line) {
        if (character == '\t') {
            const std::size_t spaces = 4 - (column % 4);
            expanded.append(spaces, ' ');
            column += spaces;
        } else {
            expanded += character;
            ++column;
        }
    }
    return expanded;
}

bool readSourceLine(
    const std::string& sourceFile,
    int lineNumber,
    std::string& line
) {
    if (sourceFile.empty() || lineNumber < 1) {
        return false;
    }
    std::ifstream source(pathFromUtf8(sourceFile));
    if (!source) {
        return false;
    }
    for (int currentLine = 1; currentLine <= lineNumber; ++currentLine) {
        if (!std::getline(source, line)) {
            return false;
        }
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return true;
}

std::string diagnosticCategory(
    zplus::DiagnosticCategory category
) {
    switch (category) {
        case zplus::DiagnosticCategory::Lexical: return "Lexical error";
        case zplus::DiagnosticCategory::Syntax: return "Syntax error";
        case zplus::DiagnosticCategory::Module: return "Module/import error";
        case zplus::DiagnosticCategory::Type: return "Type error";
        case zplus::DiagnosticCategory::Semantic: return "Semantic error";
        case zplus::DiagnosticCategory::IR: return "IR error";
        case zplus::DiagnosticCategory::Backend: return "Backend error";
        case zplus::DiagnosticCategory::Runtime: return "Runtime error";
        case zplus::DiagnosticCategory::General: return "Compiler error";
    }
    return "Compiler error";
}

zplus::DiagnosticCategory diagnosticCategoryForCode(const std::string& code) {
    if (code == "E1000") return zplus::DiagnosticCategory::Lexical;
    if (code == "E1001") return zplus::DiagnosticCategory::Syntax;
    if (code == "E2001") return zplus::DiagnosticCategory::Semantic;
    if (code == "E3001") return zplus::DiagnosticCategory::Module;
    if (code == "E4001") return zplus::DiagnosticCategory::IR;
    if (code == "E5001") return zplus::DiagnosticCategory::Backend;
    if (code == "E6001") return zplus::DiagnosticCategory::Runtime;
    return zplus::DiagnosticCategory::General;
}

std::string diagnosticSuggestion(
    const std::string& code,
    const std::string& message
) {
    if (code != "E1001") return {};
    if (message.find("expected ':'") != std::string::npos) {
        return "Add ':' at the indicated location.";
    }
    if (message.find("expected ')'") != std::string::npos) {
        if (message.find("RightBracket") != std::string::npos ||
            message.find("found ']'") != std::string::npos) {
            return "Replace ']' with ')'.";
        }
        return "Add ')' to close the expression.";
    }
    if (message.find("expected ']'") != std::string::npos) {
        return "Add ']' to close the index or array.";
    }
    if (message.find("expected '}'") != std::string::npos) {
        return "Add '}' to close the block.";
    }
    if (message.find("expected 'end'") != std::string::npos) {
        return "Add 'end' to close the block.";
    }
    if (message.find("expected 'stop'") != std::string::npos) {
        return "Add 'stop' to close the start block.";
    }
    return {};
}


void setupConsole() {

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

}


void usage() {

    std::cout
        << "Z+ Compiler " << zplus::VERSION << '\n'
        << "Usage:\n"
        << "  zp <command> <file>\n\n"

        << "Commands:\n"
        << "  build    Compile to a native executable\n"
        << "  run      Compile and run a Z+ source file\n"
        << "  check    Check a Z+ source file\n"
        << "           --language-info=json|v2 returns compiler language information\n"
        << "  dependencies  List resolved source and module files as JSON\n"
        << "  link     Link existing Z+ COFF/ELF objects\n"
        << "  version  Show compiler version\n"
        << "  help     Show this help message\n\n"

        << "Options:\n"
        << "  -o <file>    Set native executable output path (build only)\n"
        << "  --emit-obj   Write a relocatable object instead of an executable\n"
        << "  --target <windows-x86-64|linux-x86-64|x86_64-freestanding>  Select the native target\n"
        << "  --linker <gnu|lld|path>  Select the native linker (build/link)\n"
        << "  --linker-arg <arg>  Pass an argument to the native linker (repeatable)\n"
        << "  --library <file>  Link a native shared library (repeatable)\n"
        << "  --library-path <dir>  Add a native library search path (repeatable)\n"
        << "  --linker-script <file>  Use a custom ELF linker script (freestanding/link)\n"
        << "  --entry <symbol>  Use a custom executable entry symbol\n"
        << "  --nostdlib  Reject and omit hosted runtime and standard libraries\n"
        << "  --no-stack-protector  Disable stack protector instrumentation\n"
        << "  --windows-gui  Use the Windows GUI subsystem (Windows builds only)\n"
        << "  --source-stdin  Read check source from standard input\n"
        << "  -h, --help   Show this help message\n\n"

        << "Examples:\n"
        << "  zp run hello.zp\n"
        << "  zp run hello.zp -- input.txt --verbose\n"
        << "  zp check hello.zp\n"
        << "  zp build hello.zp\n";
}


void printError(
    const std::string& message,
    int line = 0,
    int column = 0,
    const std::string& sourceFile = {},
    const std::string& code = "E0001",
    zplus::DiagnosticCategory diagnosticKind = zplus::DiagnosticCategory::General,
    const std::vector<zplus::RelatedDiagnosticInformation>& relatedInformation = {}
) {

    if (diagnosticKind == zplus::DiagnosticCategory::General) {
        diagnosticKind = diagnosticCategoryForCode(code);
    }
    const std::string category = diagnosticCategory(diagnosticKind);
    const std::string suggestion = diagnosticSuggestion(code, message);
    std::string sourceLine;
    if (!sourceFile.empty() && line > 0) {
        readSourceLine(sourceFile, line, sourceLine);
    }

    if (diagnosticsJson) {
        std::cerr << "{\"severity\":\"error\",\"code\":\""
                  << jsonEscape(code) << "\",\"message\":\""
                  << jsonEscape(message) << "\",\"category\":\""
                  << jsonEscape(category) << "\",\"file\":\""
                  << jsonEscape(sourceFile) << "\",\"line\":" << line
                  << ",\"column\":" << column << ",\"sourceLine\":\""
                  << jsonEscape(sourceLine) << "\",\"suggestion\":\""
                  << jsonEscape(suggestion) << "\",\"relatedInformation\":[";
        for (std::size_t index = 0; index < relatedInformation.size(); ++index) {
            if (index != 0) std::cerr << ',';
            const auto& related = relatedInformation[index];
            std::cerr << "{\"message\":\"" << jsonEscape(related.message)
                      << "\",\"file\":\"" << jsonEscape(related.sourceFile)
                      << "\",\"line\":" << related.line
                      << ",\"column\":" << related.column << '}';
        }
        std::cerr << "]}\n";
        return;
    }

    std::cerr << "error[" << code << "] (" << category << "): "
              << message << '\n';

    if (!sourceFile.empty()) {
        std::cerr << "  --> " << sourceFile;
        if (line > 0) {
            std::cerr << ':' << line;
            if (column > 0) {
                std::cerr << ':' << column;
            }
        }
        std::cerr << '\n';

        if (line > 0 && !sourceLine.empty()) {
            const std::string expandedLine = expandTabs(sourceLine);
            std::size_t caretColumn = 0;
            std::size_t prefixLength = column > 1
                ? static_cast<std::size_t>(column - 1)
                : 0;
            if (prefixLength > sourceLine.size()) {
                prefixLength = sourceLine.size();
            }
            for (std::size_t index = 0; index < prefixLength; ++index) {
                caretColumn += sourceLine[index] == '\t'
                    ? 4 - (caretColumn % 4)
                    : 1;
            }
            const std::size_t lineWidth = std::to_string(line).size();
            std::cerr << std::string(lineWidth + 1, ' ') << "|\n"
                      << std::setw(static_cast<int>(lineWidth)) << line
                      << " | " << expandedLine << '\n'
                      << std::string(lineWidth + 1, ' ') << "| "
                      << std::string(caretColumn, ' ') << "^\n";
        }
    }
    if (!suggestion.empty()) {
        std::cerr << "  help: " << suggestion << '\n';
    }
}

void printError(const zplus::Diagnostic& diagnostic) {
    printError(
        diagnostic.message,
        static_cast<int>(diagnostic.line),
        static_cast<int>(diagnostic.column),
        diagnostic.sourceFile,
        diagnostic.code,
        diagnostic.category,
        diagnostic.relatedInformation
    );
}

std::string runtimeDisplayPath(
    const std::string& sourceFile,
    const std::vector<zplus::runtime::RuntimeStackFrame>& frames,
    const std::vector<std::string>& sourceFiles,
    const zplus::ast::Location& location
) {
    if (sourceFile.empty()) return {};
    const std::filesystem::path path = pathFromUtf8(sourceFile);
    const std::string filename = pathToUtf8(path.filename());
    if (filename.empty()) return sourceFile;

    std::unordered_set<std::string> matchingPaths;
    const auto countMatch = [&](const std::string& candidate) {
        if (candidate.empty()) return;
        if (pathToUtf8(pathFromUtf8(candidate).filename()) == filename) {
            matchingPaths.insert(candidate);
        }
    };
    countMatch(location.sourceFile);
    for (const auto& candidate : sourceFiles) countMatch(candidate);
    for (const auto& frame : frames) countMatch(frame.sourceFile);
    return matchingPaths.size() > 1 ? sourceFile : filename;
}

std::string legacyRuntimeDiagnosticMessage(
    const zplus::runtime::RuntimeDiagnostic& diagnostic
) {
    std::ostringstream message;
    const auto& location = diagnostic.location;
    if (!location.sourceFile.empty() && location.line > 0 &&
        location.column > 0) {
        message << location.sourceFile << ':' << location.line << ':'
                << location.column << ": ";
    }
    message << diagnostic.what();
    for (const auto& frame : diagnostic.frames) {
        message << "\n  at " << frame.name;
        if (!frame.sourceFile.empty() && frame.line > 0 && frame.column > 0) {
            message << " (" << frame.sourceFile << ':' << frame.line << ':'
                    << frame.column << ')';
        }
    }
    return std::string("runtime error: ") + message.str();
}

void printRuntimeDiagnostic(
    const zplus::runtime::RuntimeDiagnostic& diagnostic
) {
    std::string message = diagnostic.what();
    constexpr std::string_view runtimePrefix = "runtime error: ";
    if (message.starts_with(runtimePrefix)) {
        message.erase(0, runtimePrefix.size());
    }
    std::cerr << "error[E6001]: " << message << '\n';

    const auto& location = diagnostic.location;
    const int spanLine = location.spanStartLine;
    const int spanColumn = location.spanStartColumn;
    if (!location.sourceFile.empty()) {
        std::cerr << "  --> "
                  << runtimeDisplayPath(location.sourceFile,
                                        diagnostic.frames,
                                        diagnostic.sourceFiles, location);
        if (spanLine > 0) {
            std::cerr << ':' << spanLine;
            if (spanColumn > 0) std::cerr << ':' << spanColumn;
        }
        std::cerr << '\n';

        std::string sourceLine;
        if (readSourceLine(location.sourceFile, spanLine, sourceLine)) {
            const std::string expandedLine = expandTabs(sourceLine);
            const std::size_t lineWidth =
                std::to_string(spanLine).size();
            std::size_t caretColumn = 0;
            const std::size_t prefixLength = spanColumn > 1
                ? (std::min)(static_cast<std::size_t>(spanColumn - 1),
                             sourceLine.size())
                : 0;
            for (std::size_t index = 0; index < prefixLength; ++index) {
                caretColumn += sourceLine[index] == '\t'
                    ? 4 - (caretColumn % 4)
                    : 1;
            }
            std::size_t underlineWidth = 1;
            if (location.endLine == spanLine &&
                location.endColumn > spanColumn) {
                underlineWidth = static_cast<std::size_t>(
                    location.endColumn - spanColumn);
            } else if (spanColumn > 0 &&
                       static_cast<std::size_t>(spanColumn - 1) <
                           sourceLine.size()) {
                underlineWidth = sourceLine.size() -
                    static_cast<std::size_t>(spanColumn - 1);
            }
            underlineWidth = (std::max<std::size_t>)(1, (std::min)(
                underlineWidth,
                expandedLine.size() > caretColumn
                    ? expandedLine.size() - caretColumn
                    : std::size_t{1}));

            std::cerr << std::string(lineWidth + 1, ' ') << "|\n"
                      << std::setw(static_cast<int>(lineWidth))
                      << spanLine << " | " << expandedLine << '\n'
                      << std::string(lineWidth + 1, ' ') << "| "
                      << std::string(caretColumn, ' ')
                      << std::string(underlineWidth, '^') << '\n';
        }
    }
    for (const auto& frame : diagnostic.frames) {
        std::cerr << "  = in " << frame.name << '\n';
    }
}

void printWarning(
    const std::string& message,
    int line = 0,
    int column = 0,
    const std::string& sourceFile = {}
) {
    if (diagnosticsJson) {
        std::cerr << "{\"severity\":\"warning\",\"message\":\""
                  << jsonEscape(message) << "\",\"file\":\""
                  << jsonEscape(sourceFile) << "\",\"line\":" << line
                  << ",\"column\":" << column << "}\n";
        return;
    }

    std::cerr << "warning: " << message;
    if (!sourceFile.empty()) std::cerr << " in '" << sourceFile << "'";
    if (line > 0) std::cerr << " at " << line << ':' << column;
    std::cerr << '\n';
}

void printWarning(const zplus::Diagnostic& diagnostic) {
    printWarning(
        diagnostic.message,
        static_cast<int>(diagnostic.line),
        static_cast<int>(diagnostic.column),
        diagnostic.sourceFile
    );
}


bool validateInputFile(
    const std::string& filename
) {

    if (filename.empty()) {
        printError(
            "input filename cannot be empty"
        );

        return false;
    }

    const std::filesystem::path path = pathFromUtf8(filename);

    if (!std::filesystem::exists(path)) {
        printError(
            "file '" + filename + "' does not exist"
        );

        return false;
    }

    if (!std::filesystem::is_regular_file(path)) {
        printError(
            "'" + filename + "' is not a regular file"
        );

        return false;
    }

    return true;
}


bool compile(
    const zplus::ast::Program& program,
    zplus::ir::Module& module,
    zplus::semantic::Analyzer* analyzedBy = nullptr
) {

    zplus::semantic::Analyzer localAnalyzer;
    zplus::semantic::Analyzer& analyzer = analyzedBy ? *analyzedBy : localAnalyzer;

    const bool analyzed = analyzer.analyze(program);
    for (const auto& warning : analyzer.warnings()) {
        printWarning(warning);
    }

    if (!analyzed) {
        for (const auto& error : analyzer.errors()) {
            printError(error);
        }

        return false;
    }


    try {

        zplus::ir::IRBuilder builder;

        module = builder.build(program, analyzer.builtinRegistry());

    }
    catch (const std::exception& error) {

        printError(
            std::string("IR generation failed: ") +
            error.what()
        );

        return false;
    }

    const auto irDiagnostics = zplus::ir::verifyModule(module);
    if (!irDiagnostics.empty()) {
        for (const auto& diagnostic : irDiagnostics) {
            printError(diagnostic);
        }
        return false;
    }

    return true;
}

void printLanguageInfo(const zplus::semantic::Analyzer& analyzer, int version) {
    std::cout << "{\"protocolVersion\":" << version;
    if (version >= 2) std::cout << ",\"compatibleVersion\":1";
    std::cout << ",\"symbols\":[";
    const auto& symbols = analyzer.languageSymbols();
    for (std::size_t index = 0; index < symbols.size(); ++index) {
        if (index) std::cout << ',';
        const auto& symbol = symbols[index];
        std::cout << "{\"id\":\"" << jsonEscape(symbol.id)
                  << "\",\"name\":\"" << jsonEscape(symbol.name)
                  << "\",\"kind\":\"" << jsonEscape(symbol.kind)
                  << "\",\"type\":\"" << jsonEscape(symbol.type)
                  << "\",\"signature\":\"" << jsonEscape(symbol.signature)
                  << (version >= 2
                      ? "\",\"ownerType\":\"" + jsonEscape(symbol.ownerType)
                      : std::string{})
                  << "\",\"module\":\"" << jsonEscape(symbol.moduleName)
                  << "\",\"file\":\"" << jsonEscape(symbol.sourceFile)
                  << "\",\"scope\":" << symbol.scopeId
                  << ",\"line\":" << symbol.line
                  << ",\"column\":" << symbol.column
                  << ",\"public\":" << (symbol.isPublic ? "true" : "false")
                  << ",\"constant\":" << (symbol.isConst ? "true" : "false")
                  << ",\"builtin\":" << (symbol.isBuiltin ? "true" : "false") << '}';
    }
    std::cout << "],\"references\":[";
    const auto& references = analyzer.languageReferences();
    for (std::size_t index = 0; index < references.size(); ++index) {
        if (index) std::cout << ',';
        const auto& reference = references[index];
        std::cout << "{\"symbolId\":\"" << jsonEscape(reference.symbolId)
                  << "\",\"name\":\"" << jsonEscape(reference.name)
                  << "\",\"file\":\"" << jsonEscape(reference.sourceFile)
                  << "\",\"line\":" << reference.line
                  << ",\"column\":" << reference.column;
        if (version >= 2) {
            std::cout << ",\"role\":\"" << jsonEscape(reference.role) << '"';
        }
        std::cout << '}';
    }
    std::cout << ']';
    if (version >= 2) {
        std::cout << ",\"scopes\":[";
        const auto& scopes = analyzer.languageScopes();
        for (std::size_t index = 0; index < scopes.size(); ++index) {
            if (index) std::cout << ',';
            const auto& scope = scopes[index];
            std::cout << "{\"id\":" << scope.id
                      << ",\"parentId\":" << scope.parentId
                      << ",\"file\":\"" << jsonEscape(scope.sourceFile)
                      << "\",\"startLine\":" << scope.startLine
                      << ",\"startColumn\":" << scope.startColumn
                      << ",\"endLine\":" << scope.endLine
                      << ",\"endColumn\":" << scope.endColumn << '}';
        }
        std::cout << "],\"expressions\":[";
        const auto& expressions = analyzer.languageExpressions();
        for (std::size_t index = 0; index < expressions.size(); ++index) {
            if (index) std::cout << ',';
            const auto& expression = expressions[index];
            std::cout << "{\"file\":\"" << jsonEscape(expression.sourceFile)
                      << "\",\"kind\":\"" << jsonEscape(expression.kind)
                      << "\",\"type\":\"" << jsonEscape(expression.type)
                      << "\",\"symbolId\":\"" << jsonEscape(expression.symbolId)
                      << "\",\"line\":" << expression.line
                      << ",\"column\":" << expression.column
                      << ",\"endLine\":" << expression.endLine
                      << ",\"endColumn\":" << expression.endColumn << '}';
        }
        std::cout << ']';
    }
    std::cout << "}\n";
}


} // namespace


int runCli(
    int argc,
    char** argv
) {

    setupConsole();


    if (argc < 2) {

        usage();

        return 1;
    }


    const std::string command = argv[1];


    if (
        command == "help" ||
        command == "--help" ||
        command == "-h"
    ) {

        usage();

        return 0;
    }


    if (
        command == "version" ||
        command == "--version" ||
        command == "-v"
    ) {

        std::cout
            << zplus::COMPILER_NAME
            << ' '
            << zplus::VERSION
            << '\n';

        return 0;
    }


    if (
        command != "build" &&
        command != "run" &&
        command != "check" &&
        command != "dependencies" &&
        command != "link" &&
        command != "deps"
    ) {

        printError(
            "unknown command '" + command + "'"
        );

        std::cerr << '\n';

        usage();

        return 1;
    }


    if (argc < 3) {

        printError(
            "missing input file"
        );

        std::cerr << '\n';

        usage();

        return 1;
    }


    const std::string filename = argv[2];
    std::filesystem::path outputPath;
    bool outputPathSet = false;
    bool windowsGui = false;
    bool emitObject = false;
    std::string targetName;
    std::string linkerName;
    std::filesystem::path linkerScript;
    std::string entrySymbol;
    bool nostdlib = false;
    bool sourceFromStdin = false;
    int languageInfoVersion = 0;
    std::vector<std::string> programArguments;
    std::vector<std::filesystem::path> linkObjects;
    std::vector<std::filesystem::path> linkLibraries;
    std::vector<std::filesystem::path> librarySearchPaths;
    std::vector<std::string> linkerArguments;


    for (int i = 3; i < argc; ++i) {

        const std::string argument = argv[i];

        if (command == "run" && argument == "--") {
            for (++i; i < argc; ++i) {
                programArguments.emplace_back(argv[i]);
            }
            break;
        }

        if (
            argument == "--help" ||
            argument == "-h"
        ) {

            usage();

            return 0;
        }

        if ((command == "build" || command == "link") &&
            (argument == "-o" || argument == "--output")) {
            if (outputPathSet || i + 1 >= argc || std::string(argv[i + 1]).empty()) {
                printError("option '" + argument + "' requires exactly one output path");
                return 1;
            }
            outputPath = pathFromUtf8(argv[++i]);
            outputPathSet = true;
            continue;
        }

        if (argument == "--emit-obj") {
            if (command != "build") {
                printError("option '--emit-obj' is valid only with the build command");
                return 1;
            }
            emitObject = true;
            continue;
        }

        if (argument == "--target") {
            if ((command != "build" && command != "link") ||
                !targetName.empty() ||
                i + 1 >= argc ||
                std::string(argv[i + 1]).empty()) {
                printError("option '--target' requires exactly one target");
                return 1;
            }
            targetName = argv[++i];
            continue;
        }

        if (argument == "--linker") {
            if ((command != "link" && command != "build") || !linkerName.empty() ||
                i + 1 >= argc || std::string(argv[i + 1]).empty()) {
                printError("option '--linker' requires exactly one linker for 'build' or 'link'");
                return 1;
            }
            linkerName = argv[++i];
            continue;
        }

        if (argument == "--linker-arg") {
            if ((command != "link" && command != "build") ||
                i + 1 >= argc || std::string(argv[i + 1]).empty()) {
                printError("option '--linker-arg' requires exactly one linker argument");
                return 1;
            }
            linkerArguments.emplace_back(argv[++i]);
            continue;
        }

        if (argument == "--linker-script") {
            if (i + 1 >= argc || std::string(argv[i + 1]).empty()) {
                printError("option '--linker-script' requires exactly one path");
                return 1;
            }
            linkerScript = pathFromUtf8(argv[++i]);
            continue;
        }

        if (argument == "--entry") {
            if (i + 1 >= argc || std::string(argv[i + 1]).empty()) {
                printError("option '--entry' requires exactly one symbol");
                return 1;
            }
            entrySymbol = argv[++i];
            continue;
        }

        if (argument == "--nostdlib") {
            if (command != "build" && command != "link") {
                printError("option '--nostdlib' is valid only with build or link");
                return 1;
            }
            nostdlib = true;
            continue;
        }

        if (argument == "--no-stack-protector") {
            if (command != "build" && command != "link") {
                printError("option '--no-stack-protector' is valid only with build or link");
                return 1;
            }
            printWarning(
                "'--no-stack-protector' is unnecessary: the Z+ native backend "
                "does not emit stack-protector instrumentation");
            continue;
        }

        if (argument == "--library") {
            if (command != "link" || i + 1 >= argc ||
                std::string(argv[i + 1]).empty()) {
                printError("option '--library' requires a path for 'link'");
                return 1;
            }
            linkLibraries.push_back(pathFromUtf8(argv[++i]));
            continue;
        }

        if (argument == "--library-path") {
            if (command != "link" || i + 1 >= argc ||
                std::string(argv[i + 1]).empty()) {
                printError("option '--library-path' requires a directory for 'link'");
                return 1;
            }
            librarySearchPaths.push_back(pathFromUtf8(argv[++i]));
            continue;
        }

        if (argument == "--windows-gui") {
            if (command != "build") {
                printError("option '--windows-gui' is valid only with the build command");
                return 1;
            }
            windowsGui = true;
            continue;
        }

        if (argument == "--source-stdin") {
            if (command != "check") {
                printError("option '--source-stdin' is valid only with the check command");
                return 1;
            }
            sourceFromStdin = true;
            continue;
        }

        if (argument.starts_with("--language-info=")) {
            const std::string format = argument.substr(16);
            if (command != "check" || languageInfoVersion != 0 ||
                (format != "json" && format != "v2")) {
                printError("option '--language-info' accepts json or v2 once with the check command");
                return 1;
            }
            languageInfoVersion = format == "v2" ? 2 : 1;
            continue;
        }

        if (argument.starts_with("--diagnostics=")) {
            const std::string format = argument.substr(std::string("--diagnostics=").size());
            if (format != "json") {
                printError("unsupported diagnostic format '" + format + "'");
                return 1;
            }
            diagnosticsJson = true;
            continue;
        }

        if (command == "link" && !argument.starts_with("-")) {
            linkObjects.push_back(pathFromUtf8(argument));
            continue;
        }

        printError(
            "unknown option '" + argument + "'"
        );

        return 1;
    }

    if (command == "link") {
        if (!outputPathSet) {
            printError("link command requires -o <output>");
            return 1;
        }
        linkObjects.insert(
            linkObjects.begin(),
            pathFromUtf8(filename));
        zplus::backend::native::NativeTarget target =
            zplus::backend::native::NativeTarget::forHost();
        if (!targetName.empty()) {
            if (targetName == "windows-x86-64") {
                target = zplus::backend::native::NativeTarget::windowsX64();
            } else if (targetName == "linux-x86-64") {
                target = zplus::backend::native::NativeTarget::linuxX64();
            } else if (targetName == "x86_64-freestanding") {
                target = zplus::backend::native::NativeTarget::x86_64Freestanding();
            } else {
                printError("unknown native target '" + targetName + "'");
                return 1;
            }
        }
        zplus::backend::native::LinkRequest request;
        request.target = target;
        request.objects = std::move(linkObjects);
        request.libraries = std::move(linkLibraries);
        request.librarySearchPaths = std::move(librarySearchPaths);
        request.linkerArguments = std::move(linkerArguments);
        request.output = outputPath;
        request.linker = linkerName;
        request.linkerScript = linkerScript;
        request.entrySymbol = entrySymbol;
        request.freestanding =
            target.operatingSystem ==
            zplus::backend::native::OperatingSystem::Freestanding;
        if (nostdlib && !request.freestanding) {
            printError("'--nostdlib' requires the x86_64-freestanding target");
            return 1;
        }
        const zplus::backend::native::LinkResult result =
            zplus::backend::native::linkNativeObjects(request);
        if (result.exitCode != 0) {
            printError(
                "native linking failed" +
                (result.diagnostics.empty()
                     ? std::string{}
                     : std::string(": ") + result.diagnostics),
                0,
                0,
                {},
                "E5002");
            return result.exitCode;
        }
        std::cout << "linked: " << pathToUtf8(outputPath) << '\n';
        return 0;
    }

    std::string sourceText;
    if (sourceFromStdin) {
        std::ostringstream input;
        input << std::cin.rdbuf();
        if (std::cin.bad()) {
            printError("failed to read source from standard input");
            return 1;
        }
        sourceText = input.str();
    } else if (!validateInputFile(filename)) {
        return 1;
    }


    zplus::ModuleLoader moduleLoader;
    auto loaded = moduleLoader.load(
        pathFromUtf8(filename),
        sourceFromStdin ? &sourceText : nullptr);
    for (const auto& warning : loaded.warnings) {
        printWarning(warning);
    }
    for (const auto& diagnostic : loaded.diagnostics) {
        printError(diagnostic);
    }
    if (!loaded.diagnostics.empty() || !loaded.program) {
        return 1;
    }

    if (command == "dependencies" || command == "deps") {
        std::sort(loaded.sourceFiles.begin(), loaded.sourceFiles.end());
        std::cout << '[';
        for (std::size_t i = 0; i < loaded.sourceFiles.size(); ++i) {
            if (i != 0) std::cout << ',';
            std::cout << '"' << jsonEscape(pathToUtf8(loaded.sourceFiles[i])) << '"';
        }
        std::cout << "]\n";
        return 0;
    }


    zplus::ir::Module module;

    zplus::semantic::Analyzer languageAnalyzer;
    if (!compile(*loaded.program, module,
                 languageInfoVersion ? &languageAnalyzer : nullptr)) {
        return 1;
    }

    if (command == "build") {
        if (!outputPathSet) {
            if (emitObject) {
                outputPath = pathFromUtf8(filename).replace_extension(
                    targetName == "windows-x86-64" ? ".obj" : ".o");
            } else {
                if (targetName == "x86_64-freestanding") {
                    outputPath = pathFromUtf8(filename).replace_extension(".elf");
                } else
#ifdef _WIN32
                outputPath = pathFromUtf8(filename).replace_extension(".exe");
#else
                outputPath = pathFromUtf8(filename).replace_extension(".out");
#endif
            }
        }

        std::error_code inputPathError;
        std::error_code outputPathError;
        const auto absoluteInput = std::filesystem::weakly_canonical(
            pathFromUtf8(filename), inputPathError);
        const auto absoluteOutput = std::filesystem::weakly_canonical(outputPath, outputPathError);
        if (!inputPathError && !outputPathError && absoluteInput == absoluteOutput) {
            printError("native output path must not overwrite the source file");
            return 1;
        }

        try {
            zplus::backend::native::NativeCodeGenerator generator;
            zplus::backend::native::NativeTarget target =
                zplus::backend::native::NativeTarget::forHost();
            if (!targetName.empty()) {
                if (targetName == "windows-x86-64") {
                    target = zplus::backend::native::NativeTarget::windowsX64();
                } else if (targetName == "linux-x86-64") {
                    target = zplus::backend::native::NativeTarget::linuxX64();
                } else if (targetName == "x86_64-freestanding") {
                    target = zplus::backend::native::NativeTarget::x86_64Freestanding();
                } else {
                    throw std::runtime_error(
                        "unknown native target '" + targetName +
                        "' (expected windows-x86-64, linux-x86-64, or x86_64-freestanding)");
                }
            }
            if (nostdlib &&
                target.operatingSystem !=
                    zplus::backend::native::OperatingSystem::Freestanding) {
                throw std::runtime_error(
                    "'--nostdlib' requires the x86_64-freestanding target");
            }
            if (emitObject) {
                generator.writeObjectFile(module, outputPath, target);
            } else if (target.operatingSystem ==
                       zplus::backend::native::OperatingSystem::Freestanding) {
                const auto objectPath =
                    outputPath.parent_path() /
                    (outputPath.filename().string() + ".o");
                generator.writeObjectFile(module, objectPath, target);
                zplus::backend::native::LinkRequest request;
                request.target = target;
                request.objects = {objectPath};
                request.linker = linkerName;
                request.output = outputPath;
                request.linkerScript = linkerScript;
                request.entrySymbol = entrySymbol;
                request.linkerArguments = linkerArguments;
                request.freestanding = true;
                const auto result =
                    zplus::backend::native::linkNativeObjects(request);
                std::filesystem::remove(objectPath);
                if (result.exitCode != 0) {
                    throw std::runtime_error(
                        "freestanding ELF linking failed" +
                        (result.diagnostics.empty()
                             ? std::string{}
                             : std::string(": ") + result.diagnostics));
                }
            } else {
                const auto host =
                    zplus::backend::native::NativeTarget::forHost();
                if (target.name() != host.name()) {
                    throw std::runtime_error(
                        "cross-platform executable generation is not implemented; "
                        "use --emit-obj for a selected object target");
                }
                generator.writeExecutable(module, outputPath, windowsGui);
            }
        }
        catch (const std::exception& error) {
            printError(
                std::string("native compilation failed: ") + error.what(),
                0,
                0,
                {},
                "E5001"
            );
            return 1;
        }

        std::cout << "built: " << pathToUtf8(outputPath) << '\n';
        return 0;
    }


    if (command == "check") {

        if (languageInfoVersion) {
            printLanguageInfo(languageAnalyzer, languageInfoVersion);
            return 0;
        }

        std::cout
            << "ok: "
            << filename
            << '\n';

        return 0;
    }


    if (command == "run") {

        try {

            zplus::runtime::Runtime runtime;

            return runtime.execute(module, programArguments);

        }
        catch (const zplus::runtime::RuntimeDiagnostic& error) {
            if (diagnosticsJson) {
                printError(legacyRuntimeDiagnosticMessage(error),
                           0, 0, {}, "E6001");
            } else {
                printRuntimeDiagnostic(error);
            }
            return 1;
        }
        catch (const std::exception& error) {

            printError(
                std::string("runtime error: ") +
                error.what(),
                0,
                0,
                {},
                "E6001"
            );

            return 1;
        }
    }

    return 0;
}

#ifdef _WIN32
int wmain(int argc, wchar_t** wideArguments) {
    std::vector<std::string> converted;
    std::vector<char*> arguments;
    converted.reserve(static_cast<std::size_t>(argc));
    arguments.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        const int length = WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, wideArguments[i], -1, nullptr, 0,
            nullptr, nullptr);
        if (length <= 0) {
            std::cerr << "command-line argument is not valid Unicode\n";
            return 1;
        }
        std::string value(static_cast<std::size_t>(length), '\0');
        if (WideCharToMultiByte(
                CP_UTF8, WC_ERR_INVALID_CHARS, wideArguments[i], -1,
                value.data(), length, nullptr, nullptr) <= 0) {
            std::cerr << "failed converting a command-line argument\n";
            return 1;
        }
        value.resize(static_cast<std::size_t>(length - 1));
        converted.push_back(std::move(value));
    }
    for (std::string& value : converted) arguments.push_back(value.data());
    return runCli(argc, arguments.data());
}
#else
int main(int argc, char** argv) {
    return runCli(argc, argv);
}
#endif
