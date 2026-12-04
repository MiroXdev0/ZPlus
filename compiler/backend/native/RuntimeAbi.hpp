#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zplus::backend::native {

enum class RuntimeAbiKind {
    Exception,
    ManagedRoots,
    ManagedString,
    ManagedArray,
    ManagedStruct,
    ManagedClosure,
    Memory,
};

struct RuntimeAbiSignature {
    RuntimeAbiKind kind;
    std::string windowsSymbol;
    std::string linuxSymbol;
};

inline constexpr std::uint32_t kRuntimeAbiVersion = 1;

std::string runtimeSymbol(
    RuntimeAbiKind kind,
    bool windows
);

std::vector<RuntimeAbiSignature> runtimeAbiSignatures();

} // namespace zplus::backend::native
