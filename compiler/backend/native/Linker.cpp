#include "Linker.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

namespace zplus::backend::native {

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
    const char* linker = "ld";
    command = std::string(linker) +
        " -o " + request.output.string();
#else
    result.exitCode = 1;
    result.diagnostics = "native linking is unsupported on this host";
    return result;
#endif

    for (const std::filesystem::path& object : request.objects) {
        command += " ";
        command += std::filesystem::absolute(object).string();
    }
    for (const std::filesystem::path& library : request.libraries) {
        command += " ";
        command += library.string();
    }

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
    result.exitCode = pclose(pipe);
#endif
    result.diagnostics = captured;
    return result;
}

} // namespace zplus::backend::native
