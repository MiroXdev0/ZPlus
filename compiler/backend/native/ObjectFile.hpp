#pragma once

#include "NativeTarget.hpp"
#include "MachineIR.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zplus::backend::native {

enum class ObjectSectionKind {
    Text,
    Data,
    ReadOnlyData,
    Bss,
};

enum class ObjectSymbolBinding {
    Local,
    Global,
    Weak,
};

enum class ObjectSymbolType {
    Unknown,
    Object,
    Function,
};

enum class ObjectSymbolVisibility {
    Local,
    Global,
    External,
};

struct ObjectRelocation {
    std::size_t offset = 0;
    std::string symbol;
    MachineRelocationKind kind = MachineRelocationKind::Relative32;
    // Added to the symbol address before applying the relocation kind.
    std::int64_t addend = 0;
};

struct ObjectSection {
    std::string name;
    ObjectSectionKind kind = ObjectSectionKind::Text;
    std::size_t alignment = 1;
    std::vector<std::uint8_t> data;
    std::vector<ObjectRelocation> relocations;
};

struct ObjectSymbol {
    std::string name;
    std::string section;
    std::size_t value = 0;
    ObjectSymbolVisibility visibility = ObjectSymbolVisibility::Global;
    ObjectSymbolBinding binding = ObjectSymbolBinding::Global;
    ObjectSymbolType type = ObjectSymbolType::Unknown;
    std::size_t size = 0;
};

struct ObjectFile {
    NativeTarget target;
    std::vector<ObjectSection> sections;
    std::vector<ObjectSymbol> symbols;
};

std::vector<std::uint8_t> writeCoffObject(const ObjectFile& object);
std::vector<std::uint8_t> writeElfObject(const ObjectFile& object);

} // namespace zplus::backend::native
