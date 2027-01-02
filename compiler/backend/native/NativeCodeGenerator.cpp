#include "NativeCodeGenerator.hpp"

#include "ELFWriter.hpp"
#include "ObjectFile.hpp"
#include "PEWriter.hpp"
#include "X64CodeGenerator.hpp"
#include "../../ir/MemoryLayout.hpp"

#include <fstream>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <filesystem>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace zplus::backend::native {
namespace {

#if defined(_WIN32)
std::filesystem::path compilerDirectory() {
    std::vector<wchar_t> path(512);
    for (;;) {
        const DWORD length = GetModuleFileNameW(
            nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            throw std::runtime_error("cannot locate the running Z+ compiler executable");
        }
        if (length < path.size()) {
            return std::filesystem::path(std::wstring(path.data(), length)).parent_path();
        }
        if (path.size() > 32768) {
            throw std::runtime_error("Z+ compiler executable path is too long");
        }
        path.resize(path.size() * 2);
    }
}
#elif defined(__linux__)
std::filesystem::path compilerDirectory() {
    std::error_code error;
    const auto executable = std::filesystem::canonical("/proc/self/exe", error);
    if (error) {
        throw std::runtime_error(
            "cannot locate the running Z+ compiler executable: " + error.message());
    }
    return executable.parent_path();
}
#endif

} // namespace

std::vector<std::uint8_t> NativeCodeGenerator::generate(
    const zplus::ir::Module& module
) const {
#if !defined(_M_X64) && !defined(__x86_64__)
    (void)module;
    throw std::runtime_error("native code generation is supported only on x86-64 hosts");
#elif defined(_WIN32)
    return writePE(generateX64(module, true));
#elif defined(__linux__)
    return writeELF(generateX64(module, false));
#else
    (void)module;
    throw std::runtime_error("native code generation is supported only on Windows and Linux");
#endif
}

void NativeCodeGenerator::writeExecutable(
    const zplus::ir::Module& module,
    const std::filesystem::path& output,
    bool windowsGui
) const {
    if (output.empty()) {
        throw std::runtime_error("native output path cannot be empty");
    }

#if defined(_WIN32)
#if !defined(_M_X64) && !defined(__x86_64__)
    (void)module;
    (void)windowsGui;
    throw std::runtime_error("native code generation is supported only on x86-64 hosts");
#endif
    const NativeImage image = generateX64(module, true);
    const bool needsNativeRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "zgraphics_runtime.dll"; });
    const bool needsSQLiteRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) {
            return fixup.library == "zgraphics_runtime.dll" &&
                fixup.name.rfind("zpg_sqlite_", 0) == 0;
        });
    const bool needsAudioRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "zaudio_runtime.dll"; });
    const bool needsPhysicsRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "zphysics_runtime.dll"; });
    const bool needsInputRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "zplus_input_runtime.dll"; });
    const auto bytes = writePE(image, windowsGui);
#elif defined(__linux__)
    if (windowsGui) {
        throw std::runtime_error("the Windows GUI subsystem is available only for Windows executables");
    }
    const NativeImage image = generateX64(module, false);
    const bool needsAudioRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "libzaudio_runtime.so"; });
    const bool needsPhysicsRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "libzphysics_runtime.so"; });
    const bool needsInputRuntime = std::any_of(
        image.importFixups.begin(), image.importFixups.end(),
        [](const auto& fixup) { return fixup.library == "libzplus_input_runtime.so"; });
    const auto bytes = writeELF(image);
#else
    if (windowsGui) {
        throw std::runtime_error("the Windows GUI subsystem is available only for Windows executables");
    }
    const auto bytes = generate(module);
#endif
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
        throw std::runtime_error("native executable is too large to write");
    }

#if defined(_WIN32)
    if (needsNativeRuntime) {
        const auto runtime = compilerDirectory() / "zgraphics_runtime.dll";
        if (!std::filesystem::is_regular_file(runtime)) {
            throw std::runtime_error(
                "required native runtime 'zgraphics_runtime.dll' was not found "
                "beside the Z+ compiler at '" + runtime.string() + "'");
        }
        std::error_code directoryError;
        const auto outputDirectory = output.has_parent_path()
            ? output.parent_path()
            : std::filesystem::current_path();
        std::filesystem::create_directories(outputDirectory, directoryError);
        if (directoryError) {
            throw std::runtime_error("cannot create native output directory '" +
                                     outputDirectory.string() + "': " + directoryError.message());
        }
        const auto deployedRuntime = outputDirectory / runtime.filename();
        std::error_code copyError;
        if (std::filesystem::weakly_canonical(runtime) !=
            std::filesystem::weakly_canonical(deployedRuntime)) {
            std::filesystem::copy_file(
                runtime, deployedRuntime, std::filesystem::copy_options::overwrite_existing,
                copyError);
            if (copyError) {
                throw std::runtime_error("cannot package native graphics runtime beside output: " +
                                         copyError.message());
            }
        }
    }
    if (needsSQLiteRuntime) {
        const auto sqliteRuntime = compilerDirectory() / "sqlite3.dll";
        if (!std::filesystem::is_regular_file(sqliteRuntime)) {
            throw std::runtime_error(
                "SQLite was imported but 'sqlite3.dll' was not found beside the Z+ compiler");
        }
        std::error_code directoryError;
        const auto outputDirectory = output.has_parent_path()
            ? output.parent_path()
            : std::filesystem::current_path();
        std::filesystem::create_directories(outputDirectory, directoryError);
        if (directoryError) {
            throw std::runtime_error("cannot create native output directory '" +
                                     outputDirectory.string() + "': " + directoryError.message());
        }
        const auto deployedRuntime = outputDirectory / sqliteRuntime.filename();
        std::error_code copyError;
        if (std::filesystem::weakly_canonical(sqliteRuntime) !=
            std::filesystem::weakly_canonical(deployedRuntime)) {
            std::filesystem::copy_file(
                sqliteRuntime, deployedRuntime,
                std::filesystem::copy_options::overwrite_existing, copyError);
            if (copyError) {
                throw std::runtime_error("cannot package SQLite runtime beside output: " +
                                         copyError.message());
            }
        }
    }
#endif

#if defined(_WIN32) || defined(__linux__)
    if (needsAudioRuntime) {
#if defined(_WIN32)
        const char* runtimeName = "zaudio_runtime.dll";
#else
        const char* runtimeName = "libzaudio_runtime.so";
#endif
        const auto runtime = compilerDirectory() / runtimeName;
        if (!std::filesystem::is_regular_file(runtime)) {
            throw std::runtime_error(
                "audio was imported but required runtime '" + runtime.string() +
                "' was not found beside the Z+ compiler");
        }
        std::error_code directoryError;
        const auto outputDirectory = output.has_parent_path()
            ? output.parent_path()
            : std::filesystem::current_path();
        std::filesystem::create_directories(outputDirectory, directoryError);
        if (directoryError) {
            throw std::runtime_error("cannot create native output directory '" +
                outputDirectory.string() + "': " + directoryError.message());
        }
        const auto deployedRuntime = outputDirectory / runtime.filename();
        std::error_code copyError;
        if (std::filesystem::weakly_canonical(runtime) !=
            std::filesystem::weakly_canonical(deployedRuntime)) {
            std::filesystem::copy_file(runtime, deployedRuntime,
                std::filesystem::copy_options::overwrite_existing, copyError);
            if (copyError) {
                throw std::runtime_error("cannot package audio runtime beside output: " +
                    copyError.message());
            }
        }
    }
    if (needsPhysicsRuntime) {
#if defined(_WIN32)
        const char* runtimeName = "zphysics_runtime.dll";
#else
        const char* runtimeName = "libzphysics_runtime.so";
#endif
        const auto runtime = compilerDirectory() / runtimeName;
        if (!std::filesystem::is_regular_file(runtime)) {
            throw std::runtime_error(
                "physics was imported but required runtime '" + runtime.string() +
                "' was not found beside the Z+ compiler");
        }
        std::error_code directoryError;
        const auto outputDirectory = output.has_parent_path()
            ? output.parent_path()
            : std::filesystem::current_path();
        std::filesystem::create_directories(outputDirectory, directoryError);
        if (directoryError) {
            throw std::runtime_error("cannot create native output directory '" +
                outputDirectory.string() + "': " + directoryError.message());
        }
        const auto deployedRuntime = outputDirectory / runtime.filename();
        std::error_code copyError;
        if (std::filesystem::weakly_canonical(runtime) !=
            std::filesystem::weakly_canonical(deployedRuntime)) {
            std::filesystem::copy_file(runtime, deployedRuntime,
                std::filesystem::copy_options::overwrite_existing, copyError);
            if (copyError) {
                throw std::runtime_error("cannot package physics runtime beside output: " +
                    copyError.message());
            }
        }
    }
    if (needsInputRuntime) {
#if defined(_WIN32)
        const char* runtimeName = "zplus_input_runtime.dll";
#else
        const char* runtimeName = "libzplus_input_runtime.so";
#endif
        const auto runtime = compilerDirectory() / runtimeName;
        if (!std::filesystem::is_regular_file(runtime)) {
            throw std::runtime_error(
                "terminal input was used but the required runtime '" +
                runtime.string() + "' was not found beside the Z+ compiler");
        }
        std::error_code directoryError;
        const auto outputDirectory = output.has_parent_path()
            ? output.parent_path()
            : std::filesystem::current_path();
        std::filesystem::create_directories(outputDirectory, directoryError);
        if (directoryError) {
            throw std::runtime_error("cannot create native output directory '" +
                outputDirectory.string() + "': " + directoryError.message());
        }
        const auto deployedRuntime = outputDirectory / runtime.filename();
        std::error_code copyError;
        if (std::filesystem::weakly_canonical(runtime) !=
            std::filesystem::weakly_canonical(deployedRuntime)) {
            std::filesystem::copy_file(runtime, deployedRuntime,
                std::filesystem::copy_options::overwrite_existing, copyError);
            if (copyError) {
                throw std::runtime_error("cannot package terminal input runtime beside output: " +
                    copyError.message());
            }
        }
    }
#endif

    std::ofstream file(output, std::ios::binary | std::ios::trunc);
    if (!file) {
        throw std::runtime_error("cannot open native output file '" + output.string() + "'");
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        throw std::runtime_error("failed writing native output file '" + output.string() + "'");
    }
    file.close();
    if (!file) {
        throw std::runtime_error("failed closing native output file '" + output.string() + "'");
    }

#if !defined(_WIN32)
    std::filesystem::permissions(
        output,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_write |
            std::filesystem::perms::owner_exec |
            std::filesystem::perms::group_read |
            std::filesystem::perms::group_exec |
            std::filesystem::perms::others_read |
            std::filesystem::perms::others_exec,
        std::filesystem::perm_options::replace
    );
#endif
}

void NativeCodeGenerator::writeObjectFile(
    const zplus::ir::Module& module,
    const std::filesystem::path& output,
    const NativeTarget& target
) const {
    if (target.architecture != Architecture::X86_64) {
        throw std::runtime_error("native object output requires x86-64");
    }
    const bool windowsAbi =
        target.callingConvention == CallingConvention::MicrosoftX64;
    const NativeImage image =
        generateX64(
            module,
            windowsAbi,
            true,
            true,
            target.runtimeTarget == RuntimeTarget::Freestanding);

    ObjectFile object;
    object.target = target;
    const auto exportedSymbolName =
        [](const std::string& name) {
            const std::size_t separator = name.rfind("::");
            return separator == std::string::npos
                ? name
                : name.substr(separator + 2);
        };
    ObjectSection text;
    text.name = ".text";
    text.kind = ObjectSectionKind::Text;
    text.alignment = 16;
    text.data = image.code;
    bool ordinaryFunctionExists = false;
    for (const zplus::ir::Function& candidate : module.functions) {
        if (!candidate.external &&
            candidate.name != zplus::ir::kTopLevelEntryName &&
            candidate.name != zplus::ir::kModuleInitializerName &&
            !candidate.name.starts_with("__zp_lambda_") &&
            !candidate.name.starts_with("__zplus_default$")) {
            ordinaryFunctionExists = true;
            break;
        }
    }
    if (module.findFunction("main") || !ordinaryFunctionExists) {
        object.symbols.push_back({
            "__zplus_entry",
            ".text",
            image.entryOffset,
            ObjectSymbolVisibility::Global,
            ObjectSymbolBinding::Global,
            ObjectSymbolType::Function,
            0
        });
    }
    for (const NativeImage::CallFixup& fixup : image.callFixups) {
        text.relocations.push_back({
            fixup.displacementOffset,
            exportedSymbolName(fixup.name),
            MachineRelocationKind::Relative32
        });
    }
    for (const NativeImage::AddressFixup& fixup : image.addressFixups) {
        text.relocations.push_back({
            fixup.displacementOffset,
            exportedSymbolName(fixup.name),
            MachineRelocationKind::RipRelative32
        });
    }
    for (const NativeImage::ImportFixup& fixup : image.importFixups) {
        text.relocations.push_back({
            fixup.displacementOffset,
            fixup.name,
            MachineRelocationKind::RipRelative32
        });
        bool symbolExists = false;
        for (const ObjectSymbol& symbol : object.symbols) {
            if (symbol.name == fixup.name) symbolExists = true;
        }
        if (!symbolExists) {
            object.symbols.push_back({
                fixup.name,
                {},
                0,
                ObjectSymbolVisibility::External
            });
        }
    }
    for (const NativeImage::CallFixup& fixup : image.callFixups) {
        bool symbolExists = false;
        const std::string externalName =
            exportedSymbolName(fixup.name);
        for (const ObjectSymbol& symbol : object.symbols) {
            if (symbol.name == externalName)
                symbolExists = true;
        }
        if (!symbolExists) {
            object.symbols.push_back({
                externalName,
                {},
                0,
                ObjectSymbolVisibility::External
            });
        }
    }
    for (const NativeImage::AddressFixup& fixup : image.addressFixups) {
        bool symbolExists = false;
        const std::string externalName =
            exportedSymbolName(fixup.name);
        for (const ObjectSymbol& symbol : object.symbols) {
            if (symbol.name == externalName)
                symbolExists = true;
        }
        if (!symbolExists) {
            object.symbols.push_back({
                externalName,
                {},
                0,
                ObjectSymbolVisibility::External
            });
        }
    }
    for (const NativeImage::RelativeFixup& fixup : image.dataFixups) {
        if (fixup.targetDataOffset >
            static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) {
            throw std::runtime_error(
                "native object data relocation addend is too large");
        }
        text.relocations.push_back({
            fixup.displacementOffset,
            "__zplus_data",
            MachineRelocationKind::RipRelative32,
            static_cast<std::int64_t>(fixup.targetDataOffset)
        });
    }
    {
        std::string abiMetadata("ZPABI1\n");
        const zplus::ir::MemoryLayoutCalculator layout(module);
        for (const zplus::ir::StructType& structure : module.structTypes) {
            if (!structure.nativeLayout) continue;
            const zplus::semantic::Type type =
                zplus::semantic::Type::custom(structure.name);
            const zplus::ir::AggregateLayout aggregate = layout.layoutOf(type);
            abiMetadata += "STRUCT name=" + structure.name +
                " external=" + (structure.isExtern
                                    ? (structure.externalName.empty()
                                           ? structure.name
                                           : structure.externalName)
                                    : "-") +
                " size=" + std::to_string(aggregate.size) +
                " align=" + std::to_string(aggregate.alignment) +
                " packed=" + (structure.packed ? "1" : "0") +
                " explicit=" + std::to_string(structure.explicitAlignment) + "\n";
            for (std::size_t index = 0;
                 index < structure.fields.size(); ++index) {
                abiMetadata += "FIELD struct=" + structure.name +
                    " name=" + structure.fields[index].name +
                    " offset=" + std::to_string(aggregate.fieldOffsets[index]) +
                    " size=" + std::to_string(aggregate.fieldSizes[index]) +
                    " align=" + std::to_string(aggregate.fieldAlignments[index]) +
                    " type=" + zplus::semantic::typeName(
                        structure.fields[index].type) +
                    "\n";
            }
        }
        for (const zplus::ir::Function& function : module.functions) {
            if (function.name.empty()) continue;
            const char* callingConvention =
                function.callingConvention ==
                        zplus::semantic::CallingConvention::MicrosoftX64
                    ? "microsoft"
                    : function.callingConvention ==
                            zplus::semantic::CallingConvention::SystemVAMD64
                        ? "systemv"
                        : "target";
            abiMetadata += "FUNCTION name=" +
                exportedSymbolName(function.name) +
                " external_name=" +
                (function.externalName.empty()
                     ? "-"
                     : function.externalName) +
                " external=" + (function.external ? "1" : "0") +
                " calling=" + callingConvention +
                " return=" + zplus::semantic::typeName(function.returnType);
            abiMetadata += " params=";
            for (std::size_t index = 0;
                 index < function.parameters.size(); ++index) {
                if (index != 0) abiMetadata += ",";
                abiMetadata += zplus::semantic::typeName(
                    function.parameters[index].type);
            }
            abiMetadata += "\n";
        }
        ObjectSection abi;
        abi.name = ".zpabi";
        abi.kind = ObjectSectionKind::ReadOnlyData;
        abi.alignment = 1;
        abi.data.assign(abiMetadata.begin(), abiMetadata.end());
        abi.data.push_back('\0');
        object.sections.push_back(std::move(abi));
        object.symbols.push_back({
            "__zpabi_metadata",
            ".zpabi",
            0,
            ObjectSymbolVisibility::Local,
            ObjectSymbolBinding::Local,
            ObjectSymbolType::Object,
            abiMetadata.size() + 1
        });
    }
    object.sections.push_back(std::move(text));
    if (!image.data.empty()) {
        ObjectSection data;
        data.name = ".data";
        data.kind = ObjectSectionKind::Data;
        data.alignment = 8;
        data.data = image.data;
        object.sections.push_back(std::move(data));
        object.symbols.push_back({
            "__zplus_data",
            ".data",
            0,
            ObjectSymbolVisibility::Local,
            ObjectSymbolBinding::Local,
            ObjectSymbolType::Object,
            static_cast<std::size_t>(image.data.size())
        });
    }
    for (const zplus::ir::GlobalVariableMetadata& global :
         module.globalVariableMetadata) {
        if (global.isExtern) {
            object.symbols.push_back({
                global.externalName.empty() ? global.name : global.externalName,
                {},
                0,
                ObjectSymbolVisibility::External,
                ObjectSymbolBinding::Global,
                ObjectSymbolType::Object,
                8
            });
            continue;
        }
        std::string sectionName =
            global.sectionName.empty()
                ? (global.isReadOnly ? ".rodata" : ".data")
                : global.sectionName;
        ObjectSectionKind kind = ObjectSectionKind::Data;
        if (sectionName == ".bss" || sectionName.starts_with(".bss")) {
            kind = ObjectSectionKind::Bss;
        } else if (sectionName == ".rodata" ||
                   sectionName.starts_with(".rodata")) {
            kind = ObjectSectionKind::ReadOnlyData;
        }
        std::size_t sectionIndex = object.sections.size();
        for (std::size_t i = 0; i < object.sections.size(); ++i) {
            if (object.sections[i].name == sectionName) {
                sectionIndex = i;
                break;
            }
        }
        if (sectionIndex == object.sections.size()) {
            ObjectSection section;
            section.name = sectionName;
            section.kind = kind;
            section.alignment =
                global.alignment == 0 ? 1 : global.alignment;
            if (kind == ObjectSectionKind::Bss) {
                section.data.resize(8, 0);
            } else {
                section.data.resize(8, 0);
            }
            object.sections.push_back(std::move(section));
        } else if (kind == ObjectSectionKind::Bss ||
                   global.alignment > object.sections[sectionIndex].alignment) {
            object.sections[sectionIndex].alignment =
                std::max(object.sections[sectionIndex].alignment,
                         global.alignment == 0 ? std::size_t{1}
                                               : global.alignment);
        }
        object.symbols.push_back({
            global.externalName.empty() ? global.name : global.externalName,
            sectionName,
            0,
            global.isPublic
                ? ObjectSymbolVisibility::Global
                : ObjectSymbolVisibility::Local,
            global.isPublic
                ? ObjectSymbolBinding::Global
                : ObjectSymbolBinding::Local,
            ObjectSymbolType::Object,
            8
        });
    }
    for (const zplus::ir::Function& function : module.functions) {
        if (function.external) continue;
        ObjectSymbolVisibility visibility =
            ObjectSymbolVisibility::Global;
        if (function.name == zplus::ir::kModuleInitializerName ||
            function.name.starts_with("__zp_lambda_")) {
            visibility = ObjectSymbolVisibility::Local;
        }
        if (function.name == zplus::ir::kTopLevelEntryName) {
            visibility =
                module.findFunction("main")
                    ? ObjectSymbolVisibility::Global
                    : ObjectSymbolVisibility::Local;
        }
        const auto generated = std::find_if(
            image.functionSymbols.begin(),
            image.functionSymbols.end(),
            [&function](const NativeImage::FunctionSymbol& symbol) {
                return symbol.name == function.name;
            });
        if (generated == image.functionSymbols.end()) {
            throw std::runtime_error(
                "native object output is missing generated function '" +
                function.name + "'");
        }
        object.symbols.push_back({
            !function.externalName.empty()
                ? function.externalName
                : exportedSymbolName(function.name),
            ".text",
            generated->offset,
            visibility,
            visibility == ObjectSymbolVisibility::Local
                ? ObjectSymbolBinding::Local
                : ObjectSymbolBinding::Global,
            ObjectSymbolType::Function,
            generated->size
        });
    }

    std::vector<std::uint8_t> bytes;
    if (target.objectFormat == ObjectFormat::COFF) {
        bytes = writeCoffObject(object);
    } else if (target.objectFormat == ObjectFormat::ELF) {
        bytes = writeElfObject(object);
    } else {
        throw std::runtime_error("native object output has an unsupported object format");
    }
    std::ofstream file(output, std::ios::binary | std::ios::trunc);
    if (!file) {
        throw std::runtime_error("cannot open native object file '" +
                                 output.string() + "'");
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        throw std::runtime_error("failed writing native object file '" +
                                 output.string() + "'");
    }
}

} // namespace zplus::backend::native