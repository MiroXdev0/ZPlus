#include "X64Encoder.hpp"

#include <limits>
#include <stdexcept>

namespace zplus::backend::native {

X64Encoder::X64Encoder(mpp::native::MachineCode& code)
    : code_(code) {}

void X64Encoder::emitRex(
    bool wide,
    std::uint8_t registerIndex,
    std::uint8_t rmIndex
) {
    std::uint8_t rex = 0x40;
    if (wide) rex |= 0x08;
    if (registerIndex >= 8) rex |= 0x04;
    if (rmIndex >= 8) rex |= 0x01;
    code_.emit8(rex);
}

void X64Encoder::emitModRm(
    std::uint8_t mod,
    std::uint8_t registerIndex,
    std::uint8_t rmIndex
) {
    code_.emit8(
        static_cast<std::uint8_t>(
            (mod << 6) |
            ((registerIndex & 7) << 3) |
            (rmIndex & 7)));
}

void X64Encoder::emitMovRegReg(
    std::uint8_t destination,
    std::uint8_t source
) {
    emitRex(true, source, destination);
    code_.emit8(0x89);
    emitModRm(3, source, destination);
}

void X64Encoder::emitAddRegReg(
    std::uint8_t destination,
    std::uint8_t source
) {
    emitRex(true, source, destination);
    code_.emit8(0x01);
    emitModRm(3, source, destination);
}

void X64Encoder::emitSubRegReg(
    std::uint8_t destination,
    std::uint8_t source
) {
    emitRex(true, source, destination);
    code_.emit8(0x29);
    emitModRm(3, source, destination);
}

void X64Encoder::emitXorRegReg(
    std::uint8_t destination,
    std::uint8_t source
) {
    emitRex(true, source, destination);
    code_.emit8(0x31);
    emitModRm(3, source, destination);
}

void X64Encoder::emitMovRegImm32(
    std::uint8_t destination,
    std::uint32_t immediate
) {
    std::uint8_t rex = 0x40;
    if (destination >= 8) rex |= 0x01;
    code_.emit8(rex);
    code_.emit8(
        static_cast<std::uint8_t>(0xB8 + (destination & 7)));
    code_.emit32(immediate);
}

void X64Encoder::emitMovRegImm64(
    std::uint8_t destination,
    std::uint64_t immediate
) {
    std::uint8_t rex = 0x48;
    if (destination >= 8) rex |= 0x01;
    code_.emit8(rex);
    code_.emit8(
        static_cast<std::uint8_t>(0xB8 + (destination & 7)));
    code_.emit64(immediate);
}

void X64Encoder::emitRet() {
    code_.emit8(0xC3);
}

void X64Encoder::emitNop() {
    code_.emit8(0x90);
}

std::size_t X64Encoder::emitCallRel32Placeholder() {
    code_.emit8(0xE8);
    const std::size_t offset = code_.size();
    code_.emit32(0);
    return offset;
}

std::size_t X64Encoder::emitLeaRipRaxPlaceholder() {
    code_.emit8(0x48);
    code_.emit8(0x8D);
    code_.emit8(0x05);
    const std::size_t offset = code_.size();
    code_.emit32(0);
    return offset;
}

std::size_t X64Encoder::emitJumpRel32Placeholder(std::uint8_t opcode) {
    if (opcode == 0xFF) {
        code_.emit8(0xE9);
    } else {
        code_.emit8(0x0F);
        code_.emit8(opcode);
    }
    const std::size_t offset = code_.size();
    code_.emit32(0);
    return offset;
}

void X64Encoder::patchRel32(
    std::size_t displacementOffset,
    std::size_t targetOffset
) {
    const std::int64_t delta =
        static_cast<std::int64_t>(targetOffset) -
        static_cast<std::int64_t>(displacementOffset + 4);
    if (delta < std::numeric_limits<std::int32_t>::min() ||
        delta > std::numeric_limits<std::int32_t>::max()) {
        throw std::runtime_error("x86-64 encoder: relative displacement out of range");
    }
    code_.patch32(
        displacementOffset,
        static_cast<std::uint32_t>(static_cast<std::int32_t>(delta)));
}

} // namespace zplus::backend::native
