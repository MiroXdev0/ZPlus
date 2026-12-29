#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mpp::native {


// Raw byte buffer; X86_64 owns instruction encoding.
class MachineCode {
public:

    void emit8(std::uint8_t value);

    void emit16(std::uint16_t value);

    void emit32(std::uint32_t value);

    void emit64(std::uint64_t value);


    void emitS8(std::int8_t value);

    void emitS32(std::int32_t value);

    void emitS64(std::int64_t value);


    void emitBytes(
        const std::vector<std::uint8_t>& bytes
    );

    void emitBytes(
        const std::uint8_t* data,
        std::size_t size
    );


    const std::vector<std::uint8_t>& bytes() const;

    std::vector<std::uint8_t>& bytes();

    std::size_t size() const;

    bool empty() const;


    void clear();

    void reserve(std::size_t capacity);


    // Relative branches are patched after their target offsets are known.
    void patch8(
        std::size_t offset,
        std::uint8_t value
    );

    void patch32(
        std::size_t offset,
        std::uint32_t value
    );

    void patch64(
        std::size_t offset,
        std::uint64_t value
    );


    const std::uint8_t* data() const;

    std::uint8_t* data();


    std::string hex() const;


private:

    std::vector<std::uint8_t> bytes_;
};

} // namespace mpp::native