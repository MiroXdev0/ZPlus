#pragma once

#include "NativeTarget.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zplus::backend::native {

struct LinkRequest {
    NativeTarget target;
    std::vector<std::filesystem::path> objects;
    std::vector<std::filesystem::path> libraries;
    std::vector<std::filesystem::path> librarySearchPaths;
    std::vector<std::string> linkerArguments;
    std::filesystem::path output;
    std::string linker;
    std::filesystem::path linkerScript;
    std::string entrySymbol;
    bool freestanding = false;
    bool staticLink = true;
};

struct LinkResult {
    int exitCode = 0;
    std::string diagnostics;
};

LinkResult linkNativeObjects(const LinkRequest& request);

} // namespace zplus::backend::native
