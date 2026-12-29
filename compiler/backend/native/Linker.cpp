#include "Linker.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#if defined(__linux__)
#include <sys/wait.h>
#endif

namespace zplus::backend::native {
namespace {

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

    std::string command;
#if defined(_WIN32)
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
#elif defined(__linux__)
    const std::string linker = request.linker.empty() || request.linker == "gnu"
        ? "ld"
        : request.linker == "lld" ? "ld.lld" : std::string{};
    if (linker.empty()) {
        result.exitCode = 1;
        result.diagnostics = "unsupported Linux linker '" + request.linker +
            "' (expected 'gnu' or 'lld')";
        return result;
    }
    command = shellQuote(linker) +
        " -e __zplus_entry -o " + shellQuote(request.output.string());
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
    std::string captured;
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
    return result;
}

} // namespace zplus::backend::native
