#pragma once

#include "MachineCode.hpp"

#include <cstdint>

namespace mpp::native {


enum class Register : std::uint8_t {

    RAX = 0,
    RCX = 1,
    RDX = 2,
    RBX = 3,

    RSP = 4,
    RBP = 5,
    RSI = 6,
    RDI = 7,

    R8  = 8,
    R9  = 9,
    R10 = 10,
    R11 = 11,

    R12 = 12,
    R13 = 13,
    R14 = 14,
    R15 = 15
};


// Encodes x86-64 instructions into the supplied byte buffer.
class X86_64 {
public:

    explicit X86_64(
        MachineCode& code
    );


    void mov(
        Register destination,
        Register source
    );

    void mov(
        Register destination,
        std::uint64_t immediate
    );


    void push(
        Register reg
    );

    void pop(
        Register reg
    );


    void add(
        Register destination,
        Register source
    );

    void sub(
        Register destination,
        Register source
    );

    void imul(
        Register destination,
        Register source
    );

    void neg(
        Register reg
    );


    void cqo();

    void idiv(
        Register divisor
    );


    void cmp(
        Register left,
        Register right
    );


    void ret();

    void nop();

    void jmp(
        std::int32_t relativeOffset
    );

    void je(
        std::int32_t relativeOffset
    );

    void jne(
        std::int32_t relativeOffset
    );

    void jl(
        std::int32_t relativeOffset
    );

    void jg(
        std::int32_t relativeOffset
    );

    void jle(
        std::int32_t relativeOffset
    );

    void jge(
        std::int32_t relativeOffset
    );


    void sete(
        Register destination
    );

    void setne(
        Register destination
    );

    void setl(
        Register destination
    );

    void setg(
        Register destination
    );

    void setle(
        Register destination
    );

    void setge(
        Register destination
    );


private:

    MachineCode& code_;


    void rex(
        bool w,
        Register reg,
        Register rm
    );


    void modrm(
        std::uint8_t mod,
        Register reg,
        Register rm
    );


    static std::uint8_t low3(
        Register reg
    );

    static bool high(
        Register reg
    );
};

} // namespace mpp::native