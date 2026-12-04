#include "X86_64.hpp"

namespace mpp::native {


X86_64::X86_64(
    MachineCode& code
)
    : code_(code) {
}


std::uint8_t X86_64::low3(
    Register reg
) {
    return static_cast<std::uint8_t>(reg) & 0x07;
}


bool X86_64::high(
    Register reg
) {
    return static_cast<std::uint8_t>(reg) >= 8;
}


void X86_64::rex(
    bool w,
    Register reg,
    Register rm
) {
    std::uint8_t prefix = 0x40;

    if (w) {
        prefix |= 0x08;
    }

    if (high(reg)) {
        prefix |= 0x04;
    }

    if (high(rm)) {
        prefix |= 0x01;
    }

    code_.emit8(prefix);
}


void X86_64::modrm(
    std::uint8_t mod,
    Register reg,
    Register rm
) {
    code_.emit8(
        static_cast<std::uint8_t>(
            (mod << 6) |
            (low3(reg) << 3) |
            low3(rm)
        )
    );
}


void X86_64::mov(
    Register destination,
    Register source
) {
    rex(
        true,
        source,
        destination
    );

    code_.emit8(0x89);

    modrm(
        0x03,
        source,
        destination
    );
}


void X86_64::mov(
    Register destination,
    std::uint64_t immediate
) {
    // REX.W + B8+rd + imm64
    std::uint8_t rexPrefix = 0x48;

    if (high(destination)) {
        rexPrefix |= 0x01;
    }

    code_.emit8(rexPrefix);

    code_.emit8(
        static_cast<std::uint8_t>(
            0xB8 + low3(destination)
        )
    );

    code_.emit64(immediate);
}


void X86_64::push(
    Register reg
) {
    if (high(reg)) {
        code_.emit8(0x41);
    }

    code_.emit8(
        static_cast<std::uint8_t>(
            0x50 + low3(reg)
        )
    );
}


void X86_64::pop(
    Register reg
) {
    if (high(reg)) {
        code_.emit8(0x41);
    }

    code_.emit8(
        static_cast<std::uint8_t>(
            0x58 + low3(reg)
        )
    );
}


void X86_64::add(
    Register destination,
    Register source
) {
    // REX.W + 01 /r
    rex(
        true,
        source,
        destination
    );

    code_.emit8(0x01);

    modrm(
        0x03,
        source,
        destination
    );
}


void X86_64::sub(
    Register destination,
    Register source
) {
    // REX.W + 29 /r
    rex(
        true,
        source,
        destination
    );

    code_.emit8(0x29);

    modrm(
        0x03,
        source,
        destination
    );
}


void X86_64::imul(
    Register destination,
    Register source
) {
    // REX.W + 0F AF /r
    rex(
        true,
        destination,
        source
    );

    code_.emit8(0x0F);
    code_.emit8(0xAF);

    modrm(
        0x03,
        destination,
        source
    );
}


void X86_64::neg(
    Register reg
) {
    // REX.W + F7 /3
    rex(
        true,
        Register::RAX,
        reg
    );

    code_.emit8(0xF7);

    modrm(
        0x03,
        static_cast<Register>(3),
        reg
    );
}


void X86_64::cqo() {
    // Sign-extend RAX into RDX:RAX before signed division.
    code_.emit8(0x48);
    code_.emit8(0x99);
}


void X86_64::idiv(
    Register divisor
) {
    // REX.W + F7 /7
    rex(
        true,
        Register::RAX,
        divisor
    );

    code_.emit8(0xF7);

    modrm(
        0x03,
        static_cast<Register>(7),
        divisor
    );
}


void X86_64::cmp(
    Register left,
    Register right
) {
    // REX.W + 39 /r
    rex(
        true,
        right,
        left
    );

    code_.emit8(0x39);

    modrm(
        0x03,
        right,
        left
    );
}


void X86_64::ret() {
    code_.emit8(0xC3);
}


void X86_64::nop() {
    code_.emit8(0x90);
}


void X86_64::jmp(
    std::int32_t relativeOffset
) {
    // E9 rel32
    code_.emit8(0xE9);
    code_.emitS32(relativeOffset);
}


void X86_64::je(
    std::int32_t relativeOffset
) {
    code_.emit8(0x0F);
    code_.emit8(0x84);
    code_.emitS32(relativeOffset);
}


void X86_64::jne(
    std::int32_t relativeOffset
) {
    code_.emit8(0x0F);
    code_.emit8(0x85);
    code_.emitS32(relativeOffset);
}


void X86_64::jl(
    std::int32_t relativeOffset
) {
    code_.emit8(0x0F);
    code_.emit8(0x8C);
    code_.emitS32(relativeOffset);
}


void X86_64::jg(
    std::int32_t relativeOffset
) {
    code_.emit8(0x0F);
    code_.emit8(0x8F);
    code_.emitS32(relativeOffset);
}


void X86_64::jle(
    std::int32_t relativeOffset
) {
    code_.emit8(0x0F);
    code_.emit8(0x8E);
    code_.emitS32(relativeOffset);
}


void X86_64::jge(
    std::int32_t relativeOffset
) {
    code_.emit8(0x0F);
    code_.emit8(0x8D);
    code_.emitS32(relativeOffset);
}


void X86_64::sete(
    Register destination
) {
    // SETcc writes one byte; callers must zero-extend it when needed.
    std::uint8_t rexPrefix = 0x40;

    if (high(destination)) {
        rexPrefix |= 0x41;
    }

    code_.emit8(rexPrefix);
    code_.emit8(0x0F);
    code_.emit8(0x94);

    modrm(
        0x03,
        Register::RAX,
        destination
    );
}


void X86_64::setne(
    Register destination
) {
    std::uint8_t rexPrefix = 0x40;

    if (high(destination)) {
        rexPrefix |= 0x41;
    }

    code_.emit8(rexPrefix);
    code_.emit8(0x0F);
    code_.emit8(0x95);

    modrm(
        0x03,
        Register::RAX,
        destination
    );
}


void X86_64::setl(
    Register destination
) {
    std::uint8_t rexPrefix = 0x40;

    if (high(destination)) {
        rexPrefix |= 0x41;
    }

    code_.emit8(rexPrefix);
    code_.emit8(0x0F);
    code_.emit8(0x9C);

    modrm(
        0x03,
        Register::RAX,
        destination
    );
}


void X86_64::setg(
    Register destination
) {
    std::uint8_t rexPrefix = 0x40;

    if (high(destination)) {
        rexPrefix |= 0x41;
    }

    code_.emit8(rexPrefix);
    code_.emit8(0x0F);
    code_.emit8(0x9F);

    modrm(
        0x03,
        Register::RAX,
        destination
    );
}


void X86_64::setle(
    Register destination
) {
    std::uint8_t rexPrefix = 0x40;

    if (high(destination)) {
        rexPrefix |= 0x41;
    }

    code_.emit8(rexPrefix);
    code_.emit8(0x0F);
    code_.emit8(0x9E);

    modrm(
        0x03,
        Register::RAX,
        destination
    );
}


void X86_64::setge(
    Register destination
) {
    std::uint8_t rexPrefix = 0x40;

    if (high(destination)) {
        rexPrefix |= 0x41;
    }

    code_.emit8(rexPrefix);
    code_.emit8(0x0F);
    code_.emit8(0x9D);

    modrm(
        0x03,
        Register::RAX,
        destination
    );
}

}