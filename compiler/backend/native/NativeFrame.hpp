#pragma once

#include "NativeTarget.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zplus::backend::native {

struct FrameSavedRegister {
    std::uint8_t registerNumber = 0;
    bool isFloatingPoint = false;
    std::int32_t frameOffset = 0;
};

struct NativeFrame {
    NativeTarget target;
    std::size_t localBytes = 0;
    std::size_t spillBytes = 0;
    std::size_t outgoingArgumentBytes = 0;
    std::size_t savedRegisterBytes = 0;
    std::size_t shadowSpace = 0;
    std::size_t frameSize = 0;
    std::size_t alignment = 16;
    bool framePointer = true;
    std::vector<FrameSavedRegister> savedRegisters;

    std::size_t stackOffsetForSpill(std::size_t spillSlot) const;
};

NativeFrame buildNativeFrame(
    const NativeTarget& target,
    std::size_t localBytes,
    std::size_t spillSlots,
    std::size_t outgoingArgumentBytes,
    const std::vector<std::uint8_t>& calleeSavedIntegerRegisters,
    const std::vector<std::uint8_t>& calleeSavedFloatingRegisters
);

} // namespace zplus::backend::native
