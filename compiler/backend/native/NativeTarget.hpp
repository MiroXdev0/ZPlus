#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zplus::backend::native {

enum class Architecture {
    X86_64,
};

enum class OperatingSystem {
    Windows,
    Linux,
    Freestanding,
};

enum class ObjectFormat {
    COFF,
    ELF,
};

enum class ExecutableFormat {
    PE,
    ELF,
};

enum class CallingConvention {
    MicrosoftX64,
    SystemVAMD64,
};

enum class RuntimeTarget {
    None,
    WindowsManaged,
    LinuxInput,
    Freestanding,
};

struct NativeTarget {
    Architecture architecture = Architecture::X86_64;
    OperatingSystem operatingSystem = OperatingSystem::Windows;
    ObjectFormat objectFormat = ObjectFormat::COFF;
    ExecutableFormat executableFormat = ExecutableFormat::PE;
    CallingConvention callingConvention = CallingConvention::MicrosoftX64;
    RuntimeTarget runtimeTarget = RuntimeTarget::WindowsManaged;
    std::size_t pointerSize = 8;
    std::size_t pointerAlignment = 8;
    std::size_t stackAlignment = 16;
    std::size_t shadowSpace = 32;
    bool hasRedZone = false;

    static NativeTarget windowsX64();
    static NativeTarget linuxX64();
    static NativeTarget x86_64Freestanding();
    static NativeTarget forHost();

    std::string name() const;
};

struct AbiRegisterSet {
    std::vector<std::uint8_t> argumentIntegerRegisters;
    std::vector<std::uint8_t> argumentFloatingRegisters;
    std::vector<std::uint8_t> volatileIntegerRegisters;
    std::vector<std::uint8_t> volatileFloatingRegisters;
    std::vector<std::uint8_t> calleeSavedIntegerRegisters;
    std::vector<std::uint8_t> calleeSavedFloatingRegisters;
};

AbiRegisterSet registerSetFor(const NativeTarget& target);

} // namespace zplus::backend::native
