#include "ObjectFile.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace zplus::backend::native {
namespace {

void put16(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint16_t value) {
    if (offset > bytes.size() || bytes.size() - offset < 2)
        throw std::runtime_error("object writer: 16-bit field out of range");
    bytes[offset] = static_cast<std::uint8_t>(value);
    bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void put32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
    if (offset > bytes.size() || bytes.size() - offset < 4)
        throw std::runtime_error("object writer: 32-bit field out of range");
    for (unsigned shift = 0; shift < 32; shift += 8)
        bytes[offset++] = static_cast<std::uint8_t>(value >> shift);
}

void put64(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint64_t value) {
    if (offset > bytes.size() || bytes.size() - offset < 8)
        throw std::runtime_error("object writer: 64-bit field out of range");
    for (unsigned shift = 0; shift < 64; shift += 8)
        bytes[offset++] = static_cast<std::uint8_t>(value >> shift);
}

std::size_t alignTo(std::size_t value, std::size_t alignment) {
    if (alignment == 0)
        throw std::runtime_error("object writer: zero alignment");
    if (value > std::numeric_limits<std::size_t>::max() - (alignment - 1))
        throw std::runtime_error("object writer: alignment overflow");
    return (value + alignment - 1) & ~(alignment - 1);
}

void append32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    const std::size_t offset = bytes.size();
    bytes.resize(offset + 4);
    put32(bytes, offset, value);
}

void append64(std::vector<std::uint8_t>& bytes, std::uint64_t value) {
    const std::size_t offset = bytes.size();
    bytes.resize(offset + 8);
    put64(bytes, offset, value);
}

std::size_t findSection(const ObjectFile& object, const std::string& name) {
    for (std::size_t i = 0; i < object.sections.size(); ++i)
        if (object.sections[i].name == name)
            return i;
    return std::numeric_limits<std::size_t>::max();
}

std::size_t findSymbol(const ObjectFile& object, const std::string& name) {
    for (std::size_t i = 0; i < object.symbols.size(); ++i)
        if (object.symbols[i].name == name)
            return i;
    return std::numeric_limits<std::size_t>::max();
}

void validateObject(const ObjectFile& object) {
    if (object.target.architecture != Architecture::X86_64)
        throw std::runtime_error("object writer: target is not x86-64");
    if (object.sections.empty())
        throw std::runtime_error("object writer: at least one section is required");

    std::unordered_map<std::string, std::size_t> sectionNames;
    for (const ObjectSection& section : object.sections) {
        if (section.name.empty())
            throw std::runtime_error("object writer: section name is empty");
        if (!sectionNames.emplace(section.name, sectionNames.size()).second)
            throw std::runtime_error("object writer: duplicate section '" + section.name + "'");
    }

    std::unordered_map<std::string, std::size_t> definitions;
    for (const ObjectSymbol& symbol : object.symbols) {
        if (symbol.name.empty())
            throw std::runtime_error("object writer: symbol name is empty");
        if (symbol.visibility == ObjectSymbolVisibility::External) {
            if (!symbol.section.empty())
                throw std::runtime_error("object writer: external symbol '" + symbol.name +
                                         "' cannot have a defining section");
            continue;
        }
        if (symbol.section.empty())
            throw std::runtime_error("object writer: defined symbol '" + symbol.name +
                                     "' has no defining section");
        if (findSection(object, symbol.section) ==
            std::numeric_limits<std::size_t>::max())
            throw std::runtime_error("object writer: symbol '" + symbol.name +
                                     "' references unknown section '" + symbol.section + "'");
        if (symbol.visibility == ObjectSymbolVisibility::Global &&
            !definitions.emplace(symbol.name, 0).second)
            throw std::runtime_error("object writer: duplicate global symbol '" +
                                     symbol.name + "'");
    }

    for (const ObjectSection& section : object.sections) {
        for (const ObjectRelocation& relocation : section.relocations) {
            if (relocation.symbol.empty())
                throw std::runtime_error("object writer: relocation has an empty symbol");
            if (findSymbol(object, relocation.symbol) ==
                std::numeric_limits<std::size_t>::max())
                throw std::runtime_error("object writer: relocation references unknown symbol '" +
                                         relocation.symbol + "'");
            if (relocation.offset > section.data.size())
                throw std::runtime_error("object writer: relocation offset is outside section");
            if (relocation.kind == MachineRelocationKind::Relative32 ||
                relocation.kind == MachineRelocationKind::RipRelative32) {
                if (section.data.size() - relocation.offset < 4)
                    throw std::runtime_error("object writer: relative relocation field is truncated");
            }
            if (relocation.kind == MachineRelocationKind::Absolute64 &&
                section.data.size() - relocation.offset < 8)
                throw std::runtime_error("object writer: absolute64 relocation field is truncated");
        }
    }
}

std::size_t coffRelocationType(MachineRelocationKind kind) {
    switch (kind) {
        case MachineRelocationKind::Absolute64:
            return 1; // IMAGE_REL_AMD64_ADDR64
        case MachineRelocationKind::Relative32:
        case MachineRelocationKind::RipRelative32:
            return 4; // IMAGE_REL_AMD64_REL32
    }
    return 4;
}

} // namespace

std::vector<std::uint8_t> writeCoffObject(const ObjectFile& object) {
    if (object.target.objectFormat != ObjectFormat::COFF)
        throw std::runtime_error("COFF writer requires a COFF target");
    validateObject(object);

    constexpr std::size_t kHeader = 20;
    constexpr std::size_t kSection = 40;
    constexpr std::size_t kSymbol = 18;
    constexpr std::size_t kRelocation = 10;

    std::vector<std::uint8_t> output(kHeader, 0);
    put16(output, 0, 0x8664);
    put16(output, 2, static_cast<std::uint16_t>(object.sections.size()));
    put32(output, 4, 0);
    put32(output, 16, 0);
    put16(output, 18, 0);

    output.resize(kHeader + object.sections.size() * kSection, 0);
    std::size_t rawOffset = alignTo(output.size(), 4);
    std::vector<std::size_t> rawOffsets(object.sections.size(), 0);
    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        rawOffset = alignTo(rawOffset, object.sections[i].alignment);
        rawOffsets[i] = rawOffset;
        if (object.sections[i].kind != ObjectSectionKind::Bss)
            rawOffset += object.sections[i].data.size();
    }

    std::size_t relocationOffset = alignTo(rawOffset, 4);
    std::vector<std::size_t> relocationOffsets(object.sections.size(), 0);
    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        if (object.sections[i].relocations.empty())
            continue;
        relocationOffset = alignTo(relocationOffset, 4);
        relocationOffsets[i] = relocationOffset;
        relocationOffset += object.sections[i].relocations.size() * kRelocation;
    }

    const std::size_t symbolTableOffset =
        alignTo(relocationOffset, 4);
    const std::size_t symbolTableSize =
        object.symbols.size() * kSymbol;
    const std::size_t stringTableOffset =
        symbolTableOffset + symbolTableSize;

    std::string stringTable("\0", 1);
    auto addString = [&stringTable](const std::string& value) {
        const std::size_t offset = stringTable.size();
        stringTable.append(value);
        stringTable.push_back('\0');
        return offset;
    };
    std::vector<std::uint32_t> symbolNameOffsets(object.symbols.size(), 0);
    for (std::size_t i = 0; i < object.symbols.size(); ++i)
        if (object.symbols[i].name.size() > 8)
            symbolNameOffsets[i] =
                static_cast<std::uint32_t>(addString(object.symbols[i].name));
    const std::uint32_t stringTableSize =
        static_cast<std::uint32_t>(stringTable.size() + 4);

    output.resize(stringTableOffset + stringTableSize, 0);
    put32(output, 8, static_cast<std::uint32_t>(symbolTableOffset));
    put32(output, 12, static_cast<std::uint32_t>(object.symbols.size()));

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        const std::size_t header = kHeader + i * kSection;
        if (section.name.size() <= 8)
            std::copy(section.name.begin(), section.name.end(), output.begin() + header);
        else {
            const std::string slash = "/" + std::to_string(addString(section.name));
            if (slash.size() > 8)
                throw std::runtime_error("COFF writer: section name string offset is too large");
            std::copy(slash.begin(), slash.end(), output.begin() + header);
        }
        put32(output, header + 8, 0);
        put32(output, header + 12, 0);
        put32(output, header + 16,
              static_cast<std::uint32_t>(
                  section.kind == ObjectSectionKind::Bss
                      ? 0
                      : section.data.size()));
        put32(output, header + 20,
              static_cast<std::uint32_t>(rawOffsets[i]));
        put32(output, header + 24,
              static_cast<std::uint32_t>(relocationOffsets[i]));
        put16(output, header + 32,
              static_cast<std::uint16_t>(section.relocations.size()));
        put16(output, header + 34, 0);
        std::uint32_t characteristics =
            section.kind == ObjectSectionKind::Text ? 0x60500020u :
            section.kind == ObjectSectionKind::ReadOnlyData ? 0x40000040u :
            section.kind == ObjectSectionKind::Bss ? 0xC0300080u : 0xC0000040u;
        put32(output, header + 36, characteristics);
        if (section.kind != ObjectSectionKind::Bss)
            std::copy(section.data.begin(), section.data.end(),
                      output.begin() + rawOffsets[i]);
    }

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        if (section.kind == ObjectSectionKind::Bss)
            continue;
        for (const ObjectRelocation& relocation : section.relocations) {
            if (relocation.kind == MachineRelocationKind::Absolute64) {
                put64(
                    output,
                    rawOffsets[i] + relocation.offset,
                    static_cast<std::uint64_t>(relocation.addend));
                continue;
            }
            if (relocation.addend < std::numeric_limits<std::int32_t>::min() ||
                relocation.addend > std::numeric_limits<std::int32_t>::max()) {
                throw std::runtime_error(
                    "COFF writer: 32-bit relocation addend is out of range");
            }
            put32(
                output,
                rawOffsets[i] + relocation.offset,
                static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(relocation.addend)));
        }
    }

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        for (std::size_t r = 0; r < section.relocations.size(); ++r) {
            const ObjectRelocation& relocation = section.relocations[r];
            const std::size_t entry =
                relocationOffsets[i] + r * kRelocation;
            put32(output, entry,
                  static_cast<std::uint32_t>(relocation.offset));
            put32(output, entry + 4,
                  static_cast<std::uint32_t>(findSymbol(object, relocation.symbol)));
            put16(output, entry + 8,
                  static_cast<std::uint16_t>(coffRelocationType(relocation.kind)));
        }
    }

    for (std::size_t i = 0; i < object.symbols.size(); ++i) {
        const ObjectSymbol& symbol = object.symbols[i];
        const std::size_t entry = symbolTableOffset + i * kSymbol;
        if (symbol.name.size() <= 8)
            std::copy(symbol.name.begin(), symbol.name.end(), output.begin() + entry);
        else {
            put32(output, entry, 0);
            put32(output, entry + 4,
                  4 + symbolNameOffsets[i]);
        }
        put32(output, entry + 8,
              static_cast<std::uint32_t>(symbol.value));
        std::uint16_t sectionNumber = 0;
        if (symbol.visibility != ObjectSymbolVisibility::External)
            sectionNumber =
                static_cast<std::uint16_t>(findSection(object, symbol.section) + 1);
        put16(output, entry + 12, sectionNumber);
        put16(output, entry + 14,
              symbol.visibility == ObjectSymbolVisibility::External
                  ? 0
                  : symbol.type == ObjectSymbolType::Function
                      ? 0x20
                      : 0);
        output[entry + 16] =
            symbol.binding == ObjectSymbolBinding::Local ||
            symbol.visibility == ObjectSymbolVisibility::Local
                ? 3
                : 2;
        output[entry + 17] = 0;
    }

    put32(output, stringTableOffset,
          static_cast<std::uint32_t>(4 + stringTable.size()));
    std::copy(stringTable.begin(), stringTable.end(),
              output.begin() + stringTableOffset + 4);
    return output;
}

std::vector<std::uint8_t> writeElfObject(const ObjectFile& object) {
    if (object.target.objectFormat != ObjectFormat::ELF)
        throw std::runtime_error("ELF writer requires an ELF target");
    validateObject(object);

    constexpr std::size_t kElfHeaderSize = 64;
    constexpr std::size_t kSectionHeaderSize = 64;
    constexpr std::size_t kSymbolSize = 24;
    constexpr std::size_t kRelocationSize = 24;

    std::vector<std::uint8_t> output(kElfHeaderSize, 0);
    output[0] = 0x7f; output[1] = 'E'; output[2] = 'L'; output[3] = 'F';
    output[4] = 2; output[5] = 1; output[6] = 1;
    put16(output, 16, 1); // ET_REL
    put16(output, 18, 62); // EM_X86_64
    put32(output, 20, 1);
    put64(output, 24, 0);
    put64(output, 32, 0);
    put64(output, 40, 0);
    put32(output, 48, 0);
    put16(output, 52, kElfHeaderSize);
    put16(output, 54, 0);
    put16(output, 56, 0);
    put16(output, 58, kSectionHeaderSize);

    std::unordered_map<std::string, std::size_t> shNameOffsets;
    std::string shstr("\0", 1);
    auto addShName = [&shstr, &shNameOffsets](const std::string& name) {
        const std::size_t offset = shstr.size();
        shstr.append(name);
        shstr.push_back('\0');
        shNameOffsets.emplace(name, offset);
        return offset;
    };
    for (const ObjectSection& section : object.sections)
        addShName(section.name);
    addShName(".shstrtab");
    addShName(".strtab");
    addShName(".symtab");
    for (std::size_t i = 0; i < object.sections.size(); ++i)
        if (!object.sections[i].relocations.empty())
            addShName(".rela" + object.sections[i].name);

    std::unordered_map<std::string, std::size_t> symbolNameOffsets;
    std::string strtab("\0", 1);
    for (const ObjectSymbol& symbol : object.symbols) {
        const std::size_t offset = strtab.size();
        strtab.append(symbol.name);
        strtab.push_back('\0');
        symbolNameOffsets.emplace(symbol.name, offset);
    }

    std::vector<std::size_t> elfSymbolOrder;
    elfSymbolOrder.reserve(object.symbols.size());
    std::size_t localSymbolCount = 0;
    for (std::size_t i = 0; i < object.symbols.size(); ++i) {
        const ObjectSymbol& symbol = object.symbols[i];
        if (symbol.binding == ObjectSymbolBinding::Local ||
            symbol.visibility == ObjectSymbolVisibility::Local) {
            elfSymbolOrder.push_back(i);
            ++localSymbolCount;
        }
    }
    for (std::size_t i = 0; i < object.symbols.size(); ++i) {
        const ObjectSymbol& symbol = object.symbols[i];
        if (symbol.binding != ObjectSymbolBinding::Local &&
            symbol.visibility != ObjectSymbolVisibility::Local) {
            elfSymbolOrder.push_back(i);
        }
    }
    std::vector<std::size_t> elfSymbolIndices(object.symbols.size(), 0);
    for (std::size_t i = 0; i < elfSymbolOrder.size(); ++i) {
        elfSymbolIndices[elfSymbolOrder[i]] = i + 1;
    }

    const std::size_t objectSectionCount = object.sections.size();
    const std::size_t shstrIndex = objectSectionCount + 1;
    const std::size_t strtabIndex = objectSectionCount + 2;
    const std::size_t symtabIndex = objectSectionCount + 3;
    std::size_t nextSectionIndex = objectSectionCount + 4;
    std::unordered_map<std::string, std::size_t> relaIndices;
    for (std::size_t i = 0; i < object.sections.size(); ++i)
        if (!object.sections[i].relocations.empty())
            relaIndices.emplace(
                object.sections[i].name,
                nextSectionIndex++);

    const std::size_t finalSectionCount =
        nextSectionIndex;

    std::size_t dataOffset =
        kElfHeaderSize;
    std::vector<std::size_t> sectionOffsets(object.sections.size(), 0);
    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        dataOffset = alignTo(dataOffset, section.alignment);
        sectionOffsets[i] = dataOffset;
        if (section.kind != ObjectSectionKind::Bss)
            dataOffset += section.data.size();
    }

    dataOffset = alignTo(dataOffset, 8);
    const std::size_t shstrOffset = dataOffset;
    dataOffset += shstr.size();

    dataOffset = alignTo(dataOffset, 8);
    const std::size_t strtabOffset = dataOffset;
    dataOffset += strtab.size();

    dataOffset = alignTo(dataOffset, 8);
    const std::size_t symtabOffset = dataOffset;
    const std::size_t symbolCount = object.symbols.size() + 1;
    dataOffset += symbolCount * kSymbolSize;

    std::unordered_map<std::string, std::size_t> relaOffsets;
    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        if (object.sections[i].relocations.empty())
            continue;
        dataOffset = alignTo(dataOffset, 8);
        relaOffsets.emplace(object.sections[i].name, dataOffset);
        dataOffset += object.sections[i].relocations.size() *
                      kRelocationSize;
    }

    dataOffset = alignTo(dataOffset, 8);
    const std::size_t sectionTableOffset = dataOffset;
    dataOffset += finalSectionCount * kSectionHeaderSize;
    output.resize(dataOffset, 0);

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        if (object.sections[i].kind == ObjectSectionKind::Bss)
            continue;
        std::copy(object.sections[i].data.begin(),
                  object.sections[i].data.end(),
                  output.begin() + sectionOffsets[i]);
    }
    std::copy(shstr.begin(), shstr.end(),
              output.begin() + shstrOffset);
    std::copy(strtab.begin(), strtab.end(),
              output.begin() + strtabOffset);

    for (std::size_t i = 0; i < symbolCount; ++i) {
    }
    for (std::size_t i = 0; i < elfSymbolOrder.size(); ++i) {
        const ObjectSymbol& symbol =
            object.symbols[elfSymbolOrder[i]];
        const std::size_t entry = symtabOffset + (i + 1) * kSymbolSize;
        put32(output, entry,
              static_cast<std::uint32_t>(symbolNameOffsets.at(symbol.name)));

        std::uint8_t binding =
            symbol.binding == ObjectSymbolBinding::Weak ? 2 :
            symbol.binding == ObjectSymbolBinding::Local ||
            symbol.visibility == ObjectSymbolVisibility::Local ? 0 : 1;
        std::uint8_t type =
            symbol.visibility == ObjectSymbolVisibility::External
                ? 0
                : symbol.type == ObjectSymbolType::Function ||
                  symbol.section == ".text" ? 2 : 1;
        output[entry + 4] =
            static_cast<std::uint8_t>((binding << 4) | type);
        output[entry + 5] = 0;

        std::uint16_t sectionIndex = 0;
        if (symbol.visibility != ObjectSymbolVisibility::External) {
            const std::size_t sectionIndexInternal =
                findSection(object, symbol.section);
            sectionIndex =
                static_cast<std::uint16_t>(sectionIndexInternal + 1);
        }
        put16(output, entry + 6, sectionIndex);
        put64(output, entry + 8,
              static_cast<std::uint64_t>(symbol.value));
        put64(output, entry + 16,
              static_cast<std::uint64_t>(symbol.size));
    }

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        if (section.relocations.empty())
            continue;
        const std::size_t offset =
            relaOffsets.at(section.name);
        for (std::size_t r = 0; r < section.relocations.size(); ++r) {
            const ObjectRelocation& relocation =
                section.relocations[r];
            const std::size_t entry =
                offset + r * kRelocationSize;
            put64(output, entry,
                  static_cast<std::uint64_t>(relocation.offset));

            const std::size_t symbolIndex =
                findSymbol(object, relocation.symbol);
            std::uint32_t elfType =
                relocation.kind == MachineRelocationKind::Absolute64
                    ? 1 // R_X86_64_64
                    : relocation.kind ==
                              MachineRelocationKind::RipRelative32
                        ? 2 // R_X86_64_PC32
                        : 4; // R_X86_64_PLT32
            const std::uint64_t rInfo =
                (static_cast<std::uint64_t>(elfSymbolIndices[symbolIndex]) << 32) |
                elfType;
            put64(output, entry + 8, rInfo);

            std::int64_t addend = relocation.addend;
            if (relocation.kind != MachineRelocationKind::Absolute64) {
                if (addend < std::numeric_limits<std::int64_t>::min() + 4)
                    throw std::runtime_error(
                        "ELF writer: 32-bit relocation addend is out of range");
                addend -= 4;
            }
            put64(output, entry + 16,
                  static_cast<std::uint64_t>(addend));
        }
    }

    put64(output, 40,
          static_cast<std::uint64_t>(sectionTableOffset));
    put16(output, 60,
          static_cast<std::uint16_t>(finalSectionCount));
    put16(output, 62,
          static_cast<std::uint16_t>(shstrIndex));

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        const std::size_t header =
            sectionTableOffset + (i + 1) * kSectionHeaderSize;
        put32(output, header,
              static_cast<std::uint32_t>(shNameOffsets.at(section.name)));
        put32(output, header + 4,
              section.kind == ObjectSectionKind::Bss
                  ? 8
                  : 1);
        put64(output, header + 8,
              section.kind == ObjectSectionKind::Text ? 0x6 :
              section.kind == ObjectSectionKind::ReadOnlyData ? 0x2 :
              section.kind == ObjectSectionKind::Bss ? 0x3 : 0x3);
        put64(output, header + 16, 0);
        put64(output, header + 24,
              section.kind == ObjectSectionKind::Bss
                  ? 0
                  : static_cast<std::uint64_t>(sectionOffsets[i]));
        put64(output, header + 32,
              static_cast<std::uint64_t>(section.data.size()));
        put32(output, header + 40, 0);
        put32(output, header + 44, 0);
        put64(output, header + 48,
              static_cast<std::uint64_t>(section.alignment));
        put64(output, header + 56, 0);
    }

    const std::size_t shstrHeader =
        sectionTableOffset + shstrIndex * kSectionHeaderSize;
    put32(output, shstrHeader,
          static_cast<std::uint32_t>(shNameOffsets.at(".shstrtab")));
    put32(output, shstrHeader + 4, 3);
    put64(output, shstrHeader + 8, 0);
    put64(output, shstrHeader + 16, 0);
    put64(output, shstrHeader + 24,
          static_cast<std::uint64_t>(shstrOffset));
    put64(output, shstrHeader + 32,
          static_cast<std::uint64_t>(shstr.size()));
    put32(output, shstrHeader + 48, 1);

    const std::size_t strtabHeader =
        sectionTableOffset + strtabIndex * kSectionHeaderSize;
    put32(output, strtabHeader,
          static_cast<std::uint32_t>(shNameOffsets.at(".strtab")));
    put32(output, strtabHeader + 4, 3);
    put64(output, strtabHeader + 8, 0);
    put64(output, strtabHeader + 16, 0);
    put64(output, strtabHeader + 24,
          static_cast<std::uint64_t>(strtabOffset));
    put64(output, strtabHeader + 32,
          static_cast<std::uint64_t>(strtab.size()));
    put32(output, strtabHeader + 48, 1);

    const std::size_t symtabHeader =
        sectionTableOffset + symtabIndex * kSectionHeaderSize;
    put32(output, symtabHeader,
          static_cast<std::uint32_t>(shNameOffsets.at(".symtab")));
    put32(output, symtabHeader + 4, 2);
    put64(output, symtabHeader + 8, 0);
    put64(output, symtabHeader + 16, 0);
    put64(output, symtabHeader + 24,
          static_cast<std::uint64_t>(symtabOffset));
    put64(output, symtabHeader + 32,
          static_cast<std::uint64_t>(symbolCount * kSymbolSize));
    put32(output, symtabHeader + 40,
          static_cast<std::uint32_t>(strtabIndex));
    put32(output, symtabHeader + 44,
          static_cast<std::uint32_t>(localSymbolCount + 1));
    put64(output, symtabHeader + 48, 8);
    put64(output, symtabHeader + 56, kSymbolSize);

    for (std::size_t i = 0; i < object.sections.size(); ++i) {
        const ObjectSection& section = object.sections[i];
        if (section.relocations.empty())
            continue;
        const std::size_t relaIndex =
            relaIndices.at(section.name);
        const std::size_t header =
            sectionTableOffset + relaIndex * kSectionHeaderSize;
        const std::string relaName = ".rela" + section.name;
        put32(output, header,
              static_cast<std::uint32_t>(shNameOffsets.at(relaName)));
        put32(output, header + 4, 4);
        put64(output, header + 8, 0);
        put64(output, header + 16, 0);
        put64(output, header + 24,
              static_cast<std::uint64_t>(relaOffsets.at(section.name)));
        put64(output, header + 32,
              static_cast<std::uint64_t>(
                  section.relocations.size() * kRelocationSize));
        put32(output, header + 40,
              static_cast<std::uint32_t>(symtabIndex));
        put32(output, header + 44,
              static_cast<std::uint32_t>(i + 1));
        put64(output, header + 48, 8);
        put64(output, header + 56, kRelocationSize);
    }

    put32(output, 48, 0);
    return output;
}

} // namespace zplus::backend::native
