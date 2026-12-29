#pragma once

#include "../../ir/IR.hpp"
#include "NativeTarget.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zplus::backend::native {

struct NativeImage {
    struct RelativeFixup {
        std::size_t displacementOffset = 0;
        std::size_t targetDataOffset = 0;
    };

    struct ImportFixup {
        std::size_t displacementOffset = 0;
        std::string name;
        std::string library = "KERNEL32.dll";
    };

    struct CallFixup {
        std::size_t displacementOffset = 0;
        std::string name;
    };

    struct AddressFixup {
        std::size_t displacementOffset = 0;
        std::string name;
    };

    struct FunctionSymbol {
        std::string name;
        std::size_t offset = 0;
        std::size_t size = 0;
    };

    struct UnwindFunction {
        std::size_t beginOffset = 0;
        std::size_t endOffset = 0;
        std::uint32_t stackAllocationSize = 0;
        std::uint8_t prologueSize = 0;
        bool framePointer = false;
    };

    std::vector<std::uint8_t> code;
    std::vector<std::uint8_t> data;
    std::size_t entryOffset = 0;
    bool writableData = false;
    std::vector<RelativeFixup> dataFixups;
    std::vector<ImportFixup> importFixups;
    std::vector<CallFixup> callFixups;
    std::vector<AddressFixup> addressFixups;
    std::vector<FunctionSymbol> functionSymbols;
    std::vector<UnwindFunction> unwindFunctions;
};

class NativeCodeGenerator {
public:
    std::vector<std::uint8_t> generate(
        const zplus::ir::Module& module
    ) const;

    void writeExecutable(
        const zplus::ir::Module& module,
        const std::filesystem::path& output,
        bool windowsGui = false
    ) const;

    void writeObjectFile(
        const zplus::ir::Module& module,
        const std::filesystem::path& output,
        const NativeTarget& target
    ) const;
};

} // namespace zplus::backend::native
