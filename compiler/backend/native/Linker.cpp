#include "Linker.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#if defined(__linux__)
#include <sys/wait.h>
#endif
#if defined(_WIN32)
#include <windows.h>
#endif

namespace zplus::backend::native {
namespace {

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
