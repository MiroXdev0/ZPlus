#include "NativeFrame.hpp"

#include <stdexcept>

namespace zplus::backend::native {
namespace {

std::size_t alignTo(std::size_t value, std::size_t alignment) {
    if (alignment == 0 ||
        value > (static_cast<std::size_t>(-1)) - alignment + 1) {
        throw std::runtime_error("native frame: invalid alignment");
    }
    return (value + alignment - 1) & ~(alignment - 1);
}

} // namespace

std::size_t NativeFrame::stackOffsetForSpill(std::size_t spillSlot) const {
    if (spillSlot >= spillBytes / 8) {
        throw std::runtime_error("native frame: spill slot out of range");
    }
    return spillSlot * 8;
}

NativeFrame buildNativeFrame(
    const NativeTarget& target,
    std::size_t localBytes,
    std::size_t spillSlots,
    std::size_t outgoingArgumentBytes,
    const std::vector<std::uint8_t>& calleeSavedIntegerRegisters,
    const std::vector<std::uint8_t>& calleeSavedFloatingRegisters
) {
    NativeFrame frame;
    frame.target = target;
    frame.localBytes = localBytes;
    frame.spillBytes = spillSlots * 8;
    frame.outgoingArgumentBytes = outgoingArgumentBytes;
    frame.shadowSpace = target.shadowSpace;

    for (std::uint8_t reg : calleeSavedIntegerRegisters) {
        FrameSavedRegister saved;
        saved.registerNumber = reg;
        saved.isFloatingPoint = false;
        frame.savedRegisters.push_back(saved);
    }
    for (std::uint8_t reg : calleeSavedFloatingRegisters) {
        FrameSavedRegister saved;
        saved.registerNumber = reg;
        saved.isFloatingPoint = true;
        frame.savedRegisters.push_back(saved);
    }
    frame.savedRegisterBytes =
        frame.savedRegisters.size() * (target.pointerSize);

    std::size_t required =
        alignTo(localBytes, target.pointerAlignment) +
        alignTo(frame.spillBytes, target.pointerAlignment) +
        alignTo(frame.savedRegisterBytes, target.pointerAlignment) +
        alignTo(outgoingArgumentBytes, target.pointerAlignment) +
        target.shadowSpace;
    frame.frameSize = alignTo(required, target.stackAlignment);
    return frame;
}

} // namespace zplus::backend::native
