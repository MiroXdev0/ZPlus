#include "NativeTarget.hpp"

#include <stdexcept>

namespace zplus::backend::native {

NativeTarget NativeTarget::windowsX64() {
    NativeTarget target;
    target.architecture = Architecture::X86_64;
    target.operatingSystem = OperatingSystem::Windows;
    target.objectFormat = ObjectFormat::COFF;
    target.executableFormat = ExecutableFormat::PE;
    target.callingConvention = CallingConvention::MicrosoftX64;
    target.runtimeTarget = RuntimeTarget::WindowsManaged;
    target.pointerSize = 8;
    target.pointerAlignment = 8;
    target.stackAlignment = 16;
    target.shadowSpace = 32;
    target.hasRedZone = false;
    return target;
}

NativeTarget NativeTarget::linuxX64() {
    NativeTarget target;
    target.architecture = Architecture::X86_64;
    target.operatingSystem = OperatingSystem::Linux;
    target.objectFormat = ObjectFormat::ELF;
    target.executableFormat = ExecutableFormat::ELF;
    target.callingConvention = CallingConvention::SystemVAMD64;
    target.runtimeTarget = RuntimeTarget::LinuxInput;
    target.pointerSize = 8;
    target.pointerAlignment = 8;
    target.stackAlignment = 16;
    target.shadowSpace = 0;
    target.hasRedZone = true;
    return target;
}

NativeTarget NativeTarget::x86_64Freestanding() {
    NativeTarget target;
    target.architecture = Architecture::X86_64;
    target.operatingSystem = OperatingSystem::Freestanding;
    target.objectFormat = ObjectFormat::ELF;
    target.executableFormat = ExecutableFormat::ELF;
    target.callingConvention = CallingConvention::SystemVAMD64;
    target.runtimeTarget = RuntimeTarget::Freestanding;
    target.pointerSize = 8;
    target.pointerAlignment = 8;
    target.stackAlignment = 16;
    target.shadowSpace = 0;
    target.hasRedZone = true;
    return target;
}

NativeTarget NativeTarget::forHost() {
#if defined(_WIN32)
    return windowsX64();
#elif defined(__linux__)
    return linuxX64();
#else
    throw std::runtime_error("unsupported native host");
#endif
}

std::string NativeTarget::name() const {
    if (operatingSystem == OperatingSystem::Freestanding) {
        return "x86_64-freestanding";
    }
    if (operatingSystem == OperatingSystem::Windows) {
        return "windows-x86-64";
    }
    return "linux-x86-64";
}

AbiRegisterSet registerSetFor(const NativeTarget& target) {
    AbiRegisterSet result;
    if (target.callingConvention == CallingConvention::MicrosoftX64) {
        result.argumentIntegerRegisters = {1, 2, 8, 9};
        result.argumentFloatingRegisters = {0, 1, 2, 3};
        result.volatileIntegerRegisters = {0, 1, 2, 8, 9, 10, 11};
        result.volatileFloatingRegisters = {0, 1, 2, 3, 4, 5};
        result.calleeSavedIntegerRegisters = {3, 6, 7, 12, 13, 14, 15};
        result.calleeSavedFloatingRegisters = {
            6, 7, 8, 9, 10, 11, 12, 13, 14, 15
        };
        return result;
    }

    result.argumentIntegerRegisters = {7, 6, 2, 1, 8, 9};
    result.argumentFloatingRegisters = {0, 1, 2, 3, 4, 5, 6, 7};
    result.volatileIntegerRegisters = {0, 2, 1, 6, 7, 8, 9, 10, 11};
    result.volatileFloatingRegisters = {0, 1, 2, 3, 4, 5, 6, 7,
                                        8, 9, 10, 11, 12, 13, 14, 15};
    result.calleeSavedIntegerRegisters = {3, 12, 13, 14, 15};
    result.calleeSavedFloatingRegisters = {};
    return result;
}

} // namespace zplus::backend::native
