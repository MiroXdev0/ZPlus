#pragma once

#include "MachineCode.hpp"

#include <cstddef>
#include <cstdint>

namespace zplus::backend::native {

class X64Encoder {
public:
    explicit X64Encoder(mpp::native::MachineCode& code);

    void emitMovRegReg(std::uint8_t destination, std::uint8_t source);
    void emitAddRegReg(std::uint8_t destination, std::uint8_t source);
    void emitSubRegReg(std::uint8_t destination, std::uint8_t source);
    void emitXorRegReg(std::uint8_t destination, std::uint8_t source);
    void emitMovRegImm32(std::uint8_t destination, std::uint32_t immediate);
    void emitMovRegImm64(std::uint8_t destination, std::uint64_t immediate);
    void emitRet();
    void emitNop();
    std::size_t emitCallRel32Placeholder();
    std::size_t emitLeaRipRaxPlaceholder();
    std::size_t emitJumpRel32Placeholder(std::uint8_t opcode);
    void patchRel32(std::size_t displacementOffset, std::size_t targetOffset);

private:
    void emitRex(
        bool wide,
        std::uint8_t registerIndex,
        std::uint8_t rmIndex
    );
    void emitModRm(
        std::uint8_t mod,
        std::uint8_t registerIndex,
        std::uint8_t rmIndex
    );
    mpp::native::MachineCode& code_;
};

} // namespace zplus::backend::native
