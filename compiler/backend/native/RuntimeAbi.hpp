#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zplus::backend::native {

enum class RuntimeAbiKind {
    Exception,
    ManagedRoots,
    ManagedString,
    ManagedStringCompare,
    ManagedArray,
    ManagedArrayGet,
    ManagedArraySet,
    ManagedArrayLength,
    ManagedArrayPush,
    ManagedArrayPop,
    ManagedArrayClear,
    ManagedArrayInsert,
    ManagedArrayRemove,
    ManagedArrayContains,
    Collections,
    Json,
    ManagedStruct,
    ManagedStructGet,
    ManagedStructSet,
    ManagedStructIsType,
    ManagedClosure,
    ManagedClosureIs,
    ManagedClosureFunctionIndex,
    ManagedClosureCapture,
    InvalidFunctionCall,
    Memory,
    RawAllocate,
    RawReallocate,
    RawFree,
    RawAlignedAllocate,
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
