#include "X64CodeGenerator.hpp"

#include "MachineCode.hpp"
#include "MachineIR.hpp"
#include "NativeTarget.hpp"
#include "NativeFrame.hpp"
#include "X64Encoder.hpp"
#include "RuntimeAbi.hpp"
#include "../../ir/IRAnalysis.hpp"
#include "../../ir/MemoryLayout.hpp"
#include "../../ir/IROptimizer.hpp"
#include "../../ir/IRVerifier.hpp"
#include "../../NumericLiteral.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace zplus::backend::native {
namespace {

using zplus::ir::BasicBlock;
using zplus::ir::Function;
using zplus::ir::Instruction;
using zplus::ir::Module;
using zplus::ir::Opcode;
using zplus::ir::Parameter;
using zplus::ir::Value;
using zplus::semantic::Type;
using zplus::semantic::TypeKind;
using mpp::native::MachineCode;

std::string nativeRuntimeContext(
    const zplus::ast::Location& location,
    const std::string& functionName,
    const Module& module
) {
    std::ostringstream output;
    const int spanLine = location.spanStartLine;
    const int spanColumn = location.spanStartColumn;
    if (!location.sourceFile.empty()) {
        const std::filesystem::path sourcePath(location.sourceFile);
        const std::string basename = sourcePath.filename().string();
        std::unordered_set<std::string> pathsWithSameBasename;
        const auto inspectLocation = [&](const zplus::ast::Location& candidate) {
            if (!candidate.sourceFile.empty() &&
                std::filesystem::path(candidate.sourceFile).filename().string() ==
                    basename) {
                pathsWithSameBasename.insert(candidate.sourceFile);
            }
        };
        inspectLocation(location);
        for (const Function& function : module.functions) {
            inspectLocation(function.location);
            for (const auto& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    inspectLocation(instruction.location);
                }
            }
        }
        const std::string displayPath = pathsWithSameBasename.size() > 1
            ? location.sourceFile
            : basename;
        output << "\n  --> " << displayPath;
        if (spanLine > 0) {
            output << ':' << spanLine;
            if (spanColumn > 0) output << ':' << spanColumn;
        }
        output << '\n';

        std::string sourceLine;
        std::ifstream source(location.sourceFile);
        for (int line = 1; source && line <= spanLine; ++line) {
            if (!std::getline(source, sourceLine)) {
                sourceLine.clear();
                break;
            }
        }
        if (!sourceLine.empty() && sourceLine.back() == '\r') {
            sourceLine.pop_back();
        }
        if (!sourceLine.empty()) {
            std::string expanded;
            std::size_t caretColumn = 0;
            const std::size_t prefixLength = spanColumn > 1
                ? std::min(static_cast<std::size_t>(spanColumn - 1),
                           sourceLine.size())
                : 0;
            for (std::size_t index = 0; index < sourceLine.size(); ++index) {
                if (sourceLine[index] == '\t') {
                    const std::size_t spaces = 4 - (expanded.size() % 4);
                    expanded.append(spaces, ' ');
                    if (index < prefixLength) caretColumn += spaces;
                } else {
                    expanded.push_back(sourceLine[index]);
                    if (index < prefixLength) ++caretColumn;
                }
            }
            std::size_t underlineWidth = 1;
            if (location.endLine == spanLine &&
                location.endColumn > spanColumn) {
                underlineWidth = static_cast<std::size_t>(
                    location.endColumn - spanColumn);
            } else if (spanColumn > 0 &&
                       static_cast<std::size_t>(spanColumn - 1) <
                           sourceLine.size()) {
                underlineWidth = sourceLine.size() -
                    static_cast<std::size_t>(spanColumn - 1);
            }
            underlineWidth = std::max<std::size_t>(1, std::min(
                underlineWidth,
                expanded.size() > caretColumn
                    ? expanded.size() - caretColumn
                    : std::size_t{1}));
            const std::size_t lineWidth =
                std::to_string(spanLine).size();
            output << std::string(lineWidth + 1, ' ') << "|\n"
                   << std::setw(static_cast<int>(lineWidth)) << spanLine
                   << " | " << expanded << '\n'
                   << std::string(lineWidth + 1, ' ') << "| "
                   << std::string(caretColumn, ' ')
                   << std::string(underlineWidth, '^') << '\n';
        }
    }
    if (!functionName.empty()) output << "  = in " << functionName << '\n';
    return output.str();
}

bool isType(const Type& type, TypeKind kind) {
    if (type.kind == TypeKind::Optional && type.elementType) {
        return isType(*type.elementType, kind);
    }
    return type.kind == kind;
}

constexpr char kPendingExceptionGlobal[] = "__zplus_native_pending_exception";
constexpr char kActiveHandlerSlot[] = "__zp_active_exception_handler";
constexpr char kCleanupOriginalSlot[] = "__zp_cleanup_original_exception";
constexpr char kCleanupFirstSlot[] = "__zp_cleanup_first_exception";
constexpr char kManagedReturnValueSlot[] = "__zp_managed_return_value";
constexpr char kInterruptSavedStackSlot[] = "__zp_interrupt_saved_stack";
constexpr char kInterruptFxSaveSlot[] = "__zp_interrupt_fxsave";
constexpr char kRemainderLeftSlot[] = "__zp_remainder_left";
constexpr char kRemainderRightSlot[] = "__zp_remainder_right";
constexpr char kFunctionValueSlot[] = "__zp_function_value";
constexpr char kFunctionIndexSlot[] = "__zp_function_index";
constexpr char kAggregateSretPointerSlot[] = "__zp_aggregate_sret_pointer";
constexpr char kAggregateReturnScratchSlot[] = "__zp_aggregate_return_scratch";
constexpr char kClosureCaptureScratchPrefix[] =
    "__zp_closure_capture_scratch_";

enum Reg : std::uint8_t {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3,
    RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    R8 = 8, R9 = 9, R10 = 10, R11 = 11,
    R12 = 12, R13 = 13, R14 = 14, R15 = 15
};

struct BranchFixup {
    std::size_t offset;
    std::string target;
};

struct CallFixup {
    std::size_t offset;
    std::string target;
};

struct AddressFixup {
    std::size_t offset;
    std::string target;
};

struct SystemVArgumentLocation {
    bool floatingPoint = false;
    bool onStack = false;
    std::uint8_t registerIndex = 0;
    std::size_t stackIndex = 0;
};

enum class SystemVEightbyteClass {
    NoClass,
    Integer,
    Sse
};

struct SystemVAggregatePiece {
    SystemVEightbyteClass classification = SystemVEightbyteClass::Integer;
    std::uint8_t registerIndex = 0;
    std::size_t byteOffset = 0;
    std::size_t byteSize = 0;
};

struct SystemVAggregateClassification {
    bool memory = false;
    std::size_t size = 0;
    std::size_t alignment = 1;
    std::vector<SystemVEightbyteClass> eightbytes;
};

struct SystemVPlannedArgument {
    bool aggregate = false;
    bool onStack = false;
    bool floatingPoint = false;
    std::uint8_t registerIndex = 0;
    std::size_t stackOffset = 0;
    std::size_t stackSize = 0;
    std::vector<SystemVAggregatePiece> pieces;
};

struct SystemVCallPlan {
    bool hiddenReturnPointer = false;
    std::vector<SystemVPlannedArgument> arguments;
    std::size_t stackSize = 0;
};

std::size_t alignTo(std::size_t value, std::size_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

class CodeGenerator {
public:
    CodeGenerator(
        const Module& module,
        bool windowsAbi,
        bool allowExternalFunctions,
        bool objectMode,
        bool freestanding
    )
        : module_(module),
          windowsAbi_(windowsAbi),
          allowExternalFunctions_(allowExternalFunctions),
          objectMode_(objectMode),
          freestanding_(freestanding) {}

    NativeImage generate() {
        if (module_.functions.empty()) {
            throw std::runtime_error("native code generation requires an IR function");
        }
        validateBuiltinAvailability();
        if (!module_.globals.empty()) {
            throw std::runtime_error("native backend does not support module-level global instructions");
        }
        for (const Function& function : module_.functions) {
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    if (!zplus::ir::isValidOpcode(instruction.opcode())) {
                        const std::string_view invalidName = instruction.opcodeName();
                        throw std::runtime_error(
                            "native backend: invalid IR opcode '" +
                            (invalidName.empty() ? std::string("<invalid>")
                                                 : std::string(invalidName)) +
                            "'");
                    }
                }
            }
        }
        for (const auto& name : module_.globalVariables) {
            if (name.empty() || globalOffsets_.contains(name)) {
                throw std::runtime_error("native backend: invalid or duplicate module variable '" +
                                         name + "'");
            }
            globalOffsets_.emplace(name, data_.size());
            data_.emit64(0);
        }
        if (globalOffsets_.contains(kPendingExceptionGlobal)) {
            throw std::runtime_error(
                "native backend: module variable uses a reserved exception name");
        }
        globalOffsets_.emplace(kPendingExceptionGlobal, data_.size());
        data_.emit64(0);

        identifyManagedMemoryUse();
        bool hasIndirectCall = false;
        for (const Function& function : module_.functions) {
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    if (instruction.opcode() == Opcode::CallIndirect) {
                        hasIndirectCall = true;
                        break;
                    }
                }
            }
        }
        if (hasIndirectCall && windowsAbi_) {
            allocateSlot(kFunctionValueSlot);
            allocateSlot(kFunctionIndexSlot);
            valueTypes_[kFunctionValueSlot] = "function";
            valueTypes_[kFunctionIndexSlot] = "unknown";
        }
        if (windowsAbi_) {
            allocateSlot(kFunctionValueSlot);
            allocateSlot(kFunctionIndexSlot);
            valueTypes_[kFunctionValueSlot] = "function";
            valueTypes_[kFunctionIndexSlot] = "unknown";
        }

        for (const auto& function : module_.functions) {
            if (function.callingConvention ==
                    zplus::semantic::CallingConvention::SystemVAMD64 &&
                windowsAbi_) {
                throw std::runtime_error(
                    "native backend: System V AMD64 calling convention "
                    "cannot be used with a Microsoft x64 target");
            }
            if (function.callingConvention ==
                    zplus::semantic::CallingConvention::MicrosoftX64 &&
                !windowsAbi_) {
                throw std::runtime_error(
                    "native backend: Microsoft x64 calling convention "
                    "cannot be used with a System V AMD64 target");
            }
            if (function.external) {
                if (allowExternalFunctions_) {
                    continue;
                }
                throw std::runtime_error("native backend does not support external function '" +
                                         function.name + "'");
            }
            generateFunction(function);
        }

        generateEntryStub();
        resolveFunctionCalls();

        image_.entryOffset = entryOffset_;
        image_.writableData = !globalOffsets_.empty();
        image_.dataFixups = std::move(dataFixups_);
        image_.importFixups = std::move(importFixups_);
        for (const CallFixup& fixup : callFixups_) {
            image_.callFixups.push_back(
                {fixup.offset, fixup.target});
        }
        image_.data = std::move(data_.bytes());
        image_.code = std::move(code_.bytes());
        return std::move(image_);
    }

private:
    void validateBuiltinAvailability() const {
        for (const Function& function : module_.functions) {
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    if ((instruction.opcode() != Opcode::Call &&
                         instruction.opcode() != Opcode::DeferPush) ||
                        instruction.operands.empty()) {
                        continue;
                    }
                    const std::string& callee = instruction.operands.front().name;
                    if (module_.findFunction(callee)) continue;
                    const auto* builtin = module_.builtinRegistry.find(callee);
                    if (!builtin) continue;

                    switch (builtin->nativeAvailability) {
                        case zplus::semantic::NativeAvailability::InterpreterOnly:
                            throw std::runtime_error(
                                "native backend: builtin '" + callee +
                                "' is available only in the interpreter");
                        case zplus::semantic::NativeAvailability::WindowsX64:
                            if (!windowsAbi_) {
                                throw std::runtime_error(
                                    "native backend: builtin '" + callee +
                                    "' requires the Windows x64 runtime");
                            }
                            break;
                        case zplus::semantic::NativeAvailability::LinuxX64:
                            if (windowsAbi_) {
                                throw std::runtime_error(
                                    "native backend: builtin '" + callee +
                                    "' requires the Linux x64 runtime");
                            }
                            break;
                        case zplus::semantic::NativeAvailability::WindowsAndLinuxX64:
                        case zplus::semantic::NativeAvailability::PlatformSpecific:
                        case zplus::semantic::NativeAvailability::BackendDependent:
                            break;
                    }
                }
            }
        }
    }

    struct DeferredSite {
        std::string id;
        std::string scopeId;
        std::string callee;
        std::string flagSlot;
        std::vector<std::string> argumentSlots;
        std::vector<Value> arguments;
        std::size_t scopeDepth = 0;
        std::size_t sequence = 0;
    };

    struct HandlerSite {
        std::string label;
        std::string binding;
        std::string previousHandlerSlot;
        std::string caughtExceptionSlot;
        std::size_t scopeDepth = 0;
    };

    struct AggregateStackStorage {
        Type type;
        std::int32_t addressSlot = 0;
        std::int32_t bufferBase = 0;
        std::size_t size = 0;
        std::size_t alignment = 1;
    };

    struct ManagedRootSlot {
        std::string name;
        std::int32_t displacement = 0;
        std::size_t maskIndex = 0;
        std::uint8_t rootKind = 0;
        bool alwaysRoot = false;
        bool deferredRoot = false;
    };

    void emit8(std::uint8_t value) { code_.emit8(value); }
    void emit32(std::int32_t value) { code_.emitS32(value); }
    void emit64(std::uint64_t value) { code_.emit64(value); }

    void rex(bool wide, std::uint8_t reg, std::uint8_t rm, bool force = false) {
        std::uint8_t prefix = 0x40;
        if (wide) prefix |= 0x08;
        if (reg >= 8) prefix |= 0x04;
        if (rm >= 8) prefix |= 0x01;
        if (prefix != 0x40 || force) emit8(prefix);
    }

    void modrm(std::uint8_t mod, std::uint8_t reg, std::uint8_t rm) {
        emit8(static_cast<std::uint8_t>(
            (mod << 6) | ((reg & 7) << 3) | (rm & 7)));
    }

    void movImm(std::uint8_t reg, std::uint64_t value) {
        rex(true, 0, reg);
        emit8(static_cast<std::uint8_t>(0xB8 + (reg & 7)));
        emit64(value);
    }

    void movReg(std::uint8_t destination, std::uint8_t source) {
        rex(true, source, destination);
        emit8(0x89);
        modrm(3, source, destination);
    }

    void movLoad(std::uint8_t destination, std::int32_t displacement) {
        rex(true, destination, RBP);
        emit8(0x8B);
        modrm(2, destination, RBP);
        emit32(displacement);
    }

    void movStore(std::int32_t displacement, std::uint8_t source) {
        rex(true, source, RBP);
        emit8(0x89);
        modrm(2, source, RBP);
        emit32(displacement);
    }

    void emitBaseDisplacement(std::uint8_t base, std::int32_t displacement,
                              std::uint8_t reg) {
        modrm(2, reg, base);
        if ((base & 7) == RSP) emit8(0x24);
        emit32(displacement);
    }

    void loadRawMemory(std::uint8_t destination, std::uint8_t base,
                       std::int32_t displacement, std::size_t width) {
        if (width == 1 || width == 2) {
            rex(true, destination, base);
            emit8(0x0F);
            emit8(width == 1 ? 0xB6 : 0xB7);
        } else if (width == 4) {
            rex(false, destination, base);
            emit8(0x8B);
        } else if (width == 8) {
            rex(true, destination, base);
            emit8(0x8B);
        } else {
            throw std::runtime_error(
                "native backend: invalid aggregate load width");
        }
        emitBaseDisplacement(base, displacement, destination);
    }

    void storeRawMemory(std::uint8_t base, std::int32_t displacement,
                        std::uint8_t source, std::size_t width) {
        if (width == 2) emit8(0x66);
        rex(width == 8, source, base,
            width == 1 && (source & 7) >= 4);
        emit8(width == 1 ? 0x88 : 0x89);
        emitBaseDisplacement(base, displacement, source);
    }

    static std::size_t aggregateChunkWidth(std::size_t remaining) {
        if (remaining >= 8) return 8;
        if (remaining >= 4) return 4;
        if (remaining >= 2) return 2;
        return 1;
    }

    void loadAggregateChunk(const Value& aggregate, std::size_t byteOffset,
                            std::size_t width, std::uint8_t destination) {
        loadValue(aggregate, R10);
        if (byteOffset > static_cast<std::size_t>(
                std::numeric_limits<std::int32_t>::max())) {
            throw std::runtime_error(
                "native backend: aggregate offset is too large");
        }
        loadRawMemory(destination, R10, static_cast<std::int32_t>(byteOffset),
                      width);
    }

    void loadAggregateRegister(const Value& aggregate, std::size_t size,
                               std::uint8_t destination) {
        movImm(R11, 0);
        loadValue(aggregate, R10);
        for (std::size_t offset = 0; offset < size;) {
            const std::size_t width = aggregateChunkWidth(size - offset);
            loadRawMemory(RAX, R10, static_cast<std::int32_t>(offset), width);
            if (offset != 0) {
                emit8(0x48);
                emit8(0xC1);
                modrm(3, 4, RAX);
                emit8(static_cast<std::uint8_t>(offset * 8));
            }
            binary(0x09, R11, RAX);
            offset += width;
        }
        movReg(destination, R11);
    }

    void storeAggregateRegister(std::uint8_t base,
                                std::int32_t baseDisplacement,
                                std::uint8_t source,
                                std::size_t size) {
        const std::uint8_t scratch = base == R11 ? R10 : R11;
        movReg(scratch, source);
        for (std::size_t offset = 0; offset < size;) {
            const std::size_t width = aggregateChunkWidth(size - offset);
            movReg(RAX, scratch);
            if (offset != 0) {
                emit8(0x48);
                emit8(0xC1);
                modrm(3, 7, RAX);
                emit8(static_cast<std::uint8_t>(offset * 8));
            }
            storeRawMemory(base, baseDisplacement +
                               static_cast<std::int32_t>(offset),
                           RAX, width);
            offset += width;
        }
    }

    void storeAggregateChunk(const Value& aggregate, std::size_t byteOffset,
                             std::size_t width, std::uint8_t source) {
        loadValue(aggregate, R10);
        if (byteOffset > static_cast<std::size_t>(
                std::numeric_limits<std::int32_t>::max())) {
            throw std::runtime_error(
                "native backend: aggregate offset is too large");
        }
        storeRawMemory(R10, static_cast<std::int32_t>(byteOffset), source,
                       width);
    }

    void copyAggregateMemory(const Value& destination, const Value& source,
                             std::size_t size) {
        loadValue(destination, R11);
        loadValue(source, R10);
        for (std::size_t offset = 0; offset < size;) {
            const std::size_t width = aggregateChunkWidth(size - offset);
            if (offset > static_cast<std::size_t>(
                    std::numeric_limits<std::int32_t>::max())) {
                throw std::runtime_error(
                    "native backend: aggregate copy is too large");
            }
            loadRawMemory(RAX, R10, static_cast<std::int32_t>(offset), width);
            storeRawMemory(R11, static_cast<std::int32_t>(offset), RAX, width);
            offset += width;
        }
    }

    void xmmLoad(std::uint8_t destination, std::int32_t displacement) {
        emit8(0xF2);
        rex(false, destination, RBP);
        emit8(0x0F); emit8(0x10);
        modrm(2, destination, RBP);
        emit32(displacement);
    }

    void xmmStore(std::int32_t displacement, std::uint8_t source) {
        emit8(0xF2);
        rex(false, source, RBP);
        emit8(0x0F); emit8(0x11);
        modrm(2, source, RBP);
        emit32(displacement);
    }

    void xmmMove(std::uint8_t destination, std::uint8_t source) {
        if (destination == source) return;
        emit8(0xF2);
        rex(false, destination, source);
        emit8(0x0F); emit8(0x10);
        modrm(3, destination, source);
    }

    void xmmMoveFromGpr(std::uint8_t destination, std::uint8_t source) {
        emit8(0x66);
        rex(true, destination, source);
        emit8(0x0F); emit8(0x6E);
        modrm(3, destination, source);
    }

    void gprMoveFromXmm(std::uint8_t destination, std::uint8_t source) {
        emit8(0x66);
        rex(true, source, destination);
        emit8(0x0F); emit8(0x7E);
        modrm(3, source, destination);
    }

    void xmmBinary(std::uint8_t opcode, std::uint8_t destination,
                   std::uint8_t source) {
        emit8(0xF2);
        rex(false, destination, source);
        emit8(0x0F); emit8(opcode);
        modrm(3, destination, source);
    }

    void xmmCompare(std::uint8_t left, std::uint8_t right) {
        emit8(0x66);
        rex(false, left, right);
        emit8(0x0F); emit8(0x2E);
        modrm(3, left, right);
    }

    void convertXmmToSignedInteger(std::uint8_t destination, std::uint8_t source) {
        emit8(0xF2);
        rex(true, destination, source);
        emit8(0x0F); emit8(0x2C);
        modrm(3, destination, source);
    }

    void convertSignedIntegerToXmm(std::uint8_t destination, std::uint8_t source) {
        emit8(0xF2);
        rex(true, destination, source);
        emit8(0x0F); emit8(0x2A);
        modrm(3, destination, source);
    }

    void convertUnsignedIntegerToXmm(
        std::uint8_t destination,
        std::uint8_t source
    ) {
        movReg(R10, source);
        rex(true, 5, R10);
        emit8(0xD1);
        modrm(3, 5, R10);
        movReg(R11, source);
        movImm(RCX, 1);
        binary(0x21, R11, RCX);
        binary(0x09, R10, R11);
        convertSignedIntegerToXmm(destination, R10);
        xmmBinary(0x58, destination, destination);
    }

    void movStoreZero(std::int32_t displacement) {
        emit8(0x48);
        emit8(0xC7);
        modrm(2, 0, RBP);
        emit32(displacement);
        emit32(0);
    }

    void movByteImmediate(std::int32_t displacement, std::uint8_t value) {
        emit8(0xC6);
        modrm(2, 0, RBP);
        emit32(displacement);
        emit8(value);
    }

    void leaRbp(std::uint8_t destination, std::int32_t displacement) {
        rex(true, destination, RBP);
        emit8(0x8D);
        modrm(2, destination, RBP);
        emit32(displacement);
    }

    void leaRsp(std::uint8_t destination, std::int32_t displacement) {
        rex(true, destination, RSP);
        emit8(0x8D);
        modrm(2, destination, RSP);
        emit8(0x24);
        emit32(displacement);
    }

    void leaRip(std::uint8_t destination, std::size_t targetDataOffset) {
        rex(true, destination, 5);
        emit8(0x8D);
        modrm(0, destination, 5);
        const std::size_t offset = code_.size();
        emit32(0);
        dataFixups_.push_back({offset, targetDataOffset});
    }

    void loadGlobal(const std::string& name, std::uint8_t destination) {
        const auto found = globalOffsets_.find(name);
        if (found == globalOffsets_.end()) {
            throw std::runtime_error("native backend: undefined module variable '" + name + "'");
        }
        rex(true, destination, 5);
        emit8(0x8B);
        modrm(0, destination, 5);
        const std::size_t offset = code_.size();
        emit32(0);
        dataFixups_.push_back({offset, found->second});
    }

    void storeGlobal(const std::string& name, std::uint8_t source) {
        const auto found = globalOffsets_.find(name);
        if (found == globalOffsets_.end()) {
            throw std::runtime_error("native backend: undefined module variable '" + name + "'");
        }
        rex(true, source, 5);
        emit8(0x89);
        modrm(0, source, 5);
        const std::size_t offset = code_.size();
        emit32(0);
        dataFixups_.push_back({offset, found->second});
    }

    void loadVariable(const std::string& name, std::uint8_t destination) {
        if (globalOffsets_.contains(name)) loadGlobal(name, destination);
        else movLoad(destination, slot(name));
    }

    void storeVariable(const std::string& name, std::uint8_t source) {
        if (globalOffsets_.contains(name)) storeGlobal(name, source);
        else movStore(slot(name), source);
    }

    void loadXmmValue(const Value& value, std::uint8_t destination) {
        const std::string valueType = inferredType(value);
        if (isInteger(value)) {
            loadValue(value, RAX);
            if (isUnsignedInteger(value)) {
                convertUnsignedIntegerToXmm(destination, RAX);
            } else {
                convertSignedIntegerToXmm(destination, RAX);
            }
            return;
        }
        if (globalOffsets_.contains(value.name)) {
            loadGlobal(value.name, RAX);
            xmmMoveFromGpr(destination, RAX);
            return;
        }
        if (const auto allocated = xmmRegisters_.find(value.name);
            allocated != xmmRegisters_.end()) {
            xmmMove(destination, allocated->second);
            return;
        }
        if (const auto found = slots_.find(value.name); found != slots_.end()) {
            xmmLoad(destination, found->second);
            return;
        }
        if (value.kind != Value::Kind::Number) {
            throw std::runtime_error(
                "native backend: expected a numeric value, got '" + value.name + "'");
        }
        double number = 0.0;
        if (!zplus::numeric::parseLiteral(value.name, number)) {
            throw std::runtime_error(
                "native backend: invalid numeric literal '" + value.name + "'");
        }
        movImm(RAX, std::bit_cast<std::uint64_t>(number));
        xmmMoveFromGpr(destination, RAX);
    }

    std::uint8_t loadXmmOperand(
        const Value& value,
        std::uint8_t scratch
    ) {
        if (const auto allocated = xmmRegisters_.find(value.name);
            allocated != xmmRegisters_.end()) {
            return allocated->second;
        }
        loadXmmValue(value, scratch);
        return scratch;
    }

    bool emitAllocatedXmmBinary(
        const Instruction& instruction,
        std::uint8_t opcode
    ) {
        const auto result = xmmRegisters_.find(instruction.result);
        if (result == xmmRegisters_.end()) return false;

        const std::uint8_t destination = result->second;
        const std::uint8_t left = loadXmmOperand(
            instruction.operands[0], destination);
        if (left != destination) xmmMove(destination, left);

        const std::uint8_t right = loadXmmOperand(
            instruction.operands[1], 0);
        xmmBinary(opcode, destination, right);
        return true;
    }

    void emitFloatingRemainder(
        const Instruction& instruction,
        const std::string& functionName
    ) {
        requireOperands(instruction, 2);
        const std::int32_t leftSlot = slot(kRemainderLeftSlot);
        const std::int32_t rightSlot = slot(kRemainderRightSlot);

        loadXmmValue(instruction.operands[0], 0);
        xmmStore(leftSlot, 0);
        loadXmmValue(instruction.operands[1], 0);
        xmmStore(rightSlot, 0);

        const std::string zeroLabel =
            "__fprem_zero_" + std::to_string(uniqueLabel_++);
        const std::string remainderLabel =
            "__fprem_remainder_" + std::to_string(uniqueLabel_++);
        xmmLoad(0, rightSlot);
        movImm(RAX, 0);
        xmmMoveFromGpr(1, RAX);
        xmmCompare(0, 1);
        emitJump(0x84, zeroLabel);
        emitJump(0xFF, remainderLabel);
        localLabels_[zeroLabel] = code_.size();
        emitRuntimeFailure("modulo by zero", instruction.location,
                           functionName);
        localLabels_[remainderLabel] = code_.size();

        const std::string loopLabel =
            "__fprem_loop_" + std::to_string(uniqueLabel_++);
        emit8(0xDD);
        modrm(2, 0, RBP);
        emit32(rightSlot);
        emit8(0xDD);
        modrm(2, 0, RBP);
        emit32(leftSlot);
        localLabels_[loopLabel] = code_.size();
        emit8(0xD9); emit8(0xF8);
        emit8(0x9B); emit8(0xDF); emit8(0xE0);
        emit8(0xF6); emit8(0xC4); emit8(0x04);
        emitJump(0x85, loopLabel);
        emit8(0xD9); emit8(0xD9);
        emit8(0xDD);
        modrm(2, 3, RBP);
        emit32(leftSlot);

        if (instruction.opcode() == Opcode::ModAssign) {
            xmmLoad(0, leftSlot);
            storeXmmVariable(instruction.operands[0].name, 0);
            return;
        }

        const auto allocated = xmmRegisters_.find(instruction.result);
        const std::uint8_t destination = allocated == xmmRegisters_.end()
            ? 0
            : allocated->second;
        xmmLoad(destination, leftSlot);
        if (allocated == xmmRegisters_.end()) {
            storeXmmResult(instruction, destination);
        }
    }

    void loadXmmVariable(const std::string& name, std::uint8_t destination) {
        if (globalOffsets_.contains(name)) {
            loadGlobal(name, RAX);
            xmmMoveFromGpr(destination, RAX);
        } else if (const auto allocated = xmmRegisters_.find(name);
                   allocated != xmmRegisters_.end()) {
            xmmMove(destination, allocated->second);
        } else {
            xmmLoad(destination, slot(name));
        }
    }

    void storeXmmResult(const Instruction& instruction, std::uint8_t source) {
        if (!instruction.result.empty()) {
            if (const auto allocated = xmmRegisters_.find(instruction.result);
                allocated != xmmRegisters_.end()) {
                xmmMove(allocated->second, source);
            } else {
                xmmStore(slot(instruction.result), source);
            }
        }
    }

    void storeXmmVariable(const std::string& name, std::uint8_t source) {
        if (globalOffsets_.contains(name)) {
            gprMoveFromXmm(RAX, source);
            storeGlobal(name, RAX);
        } else if (const auto allocated = xmmRegisters_.find(name);
                   allocated != xmmRegisters_.end()) {
            xmmMove(allocated->second, source);
        } else {
            xmmStore(slot(name), source);
        }
    }

    bool isEnumTypeName(const std::string& typeName) const {
        const std::string exact = "enum:" + typeName;
        if (std::find(module_.types.begin(), module_.types.end(), exact) !=
            module_.types.end()) {
            return true;
        }
        return std::any_of(
            module_.types.begin(),
            module_.types.end(),
            [&typeName](const std::string& type) {
                return type.starts_with("enum:") &&
                    type.size() > typeName.size() &&
                    type.ends_with("::" + typeName);
            });
    }

    bool isNumeric(const Value& value) const {
        const std::string type = inferredType(value);
        return type == "number" || isEnumTypeName(type);
    }

    TypeKind integerType(const Value& value) const {
        if (zplus::semantic::isIntegerType(value.type.kind)) {
            return value.type.kind;
        }
        const std::string type = inferredType(value);
        if (type == "int") return TypeKind::Int;
        if (type == "i8") return TypeKind::I8;
        if (type == "i16") return TypeKind::I16;
        if (type == "i32") return TypeKind::I32;
        if (type == "i64") return TypeKind::I64;
        if (type == "u8") return TypeKind::U8;
        if (type == "u16") return TypeKind::U16;
        if (type == "u32") return TypeKind::U32;
        if (type == "u64") return TypeKind::U64;
        if (type == "isize") return TypeKind::ISize;
        if (type == "usize") return TypeKind::USize;
        return TypeKind::Unknown;
    }

    bool isInteger(const Value& value) const {
        return zplus::semantic::isIntegerType(integerType(value));
    }

    bool isUnsignedInteger(const Value& value) const {
        const TypeKind type = integerType(value);
        return zplus::semantic::isIntegerType(type) &&
            !zplus::semantic::isSignedIntegerType(type);
    }

    bool isUnsignedCommonInteger(
        const Value& left,
        const Value& right
    ) const {
        const TypeKind leftType = integerType(left);
        const TypeKind rightType = integerType(right);
        if (!zplus::semantic::isIntegerType(leftType) ||
            !zplus::semantic::isIntegerType(rightType)) {
            return false;
        }
        const auto common = zplus::semantic::commonIntegerType(
            zplus::semantic::Type(leftType),
            zplus::semantic::Type(rightType));
        return zplus::semantic::isIntegerType(common.kind) &&
            !zplus::semantic::isSignedIntegerType(common.kind);
    }

    bool isNumericArgument(const Value& value) const {
        return isType(value.type, TypeKind::Number) ||
            isInteger(value) ||
            isNumeric(value);
    }

    bool isNumericName(const std::string& value) const {
        const auto local = valueTypes_.find(value);
        if (local != valueTypes_.end()) {
            return local->second == "number" || isEnumTypeName(local->second);
        }
        const auto global = globalTypes_.find(value);
        return global != globalTypes_.end() &&
            (global->second == "number" || isEnumTypeName(global->second));
    }

    void binary(std::uint8_t opcode, std::uint8_t destination, std::uint8_t source) {
        rex(true, source, destination);
        emit8(opcode);
        modrm(3, source, destination);
    }

    void imul(std::uint8_t destination, std::uint8_t source) {
        rex(true, destination, source);
        emit8(0x0F);
        emit8(0xAF);
        modrm(3, destination, source);
    }

    void cmp(std::uint8_t left, std::uint8_t right) {
        rex(true, right, left);
        emit8(0x39);
        modrm(3, right, left);
    }

    void testRax() {
        emit8(0x48);
        emit8(0x85);
        emit8(0xC0);
    }

    void testRegister(std::uint8_t reg) {
        rex(true, reg, reg);
        emit8(0x85);
        modrm(3, reg, reg);
    }

    void jumpRegister(std::uint8_t reg) {
        rex(true, 4, reg);
        emit8(0xFF);
        modrm(3, 4, reg);
    }

    void leaCodeLabel(std::uint8_t destination, const std::string& target) {
        rex(true, destination, 5);
        emit8(0x8D);
        modrm(0, destination, 5);
        const std::size_t offset = code_.size();
        emit32(0);
        branchFixups_.push_back({offset, target});
    }

    void setCondition(std::uint8_t condition) {
        movImm(RAX, 0);
        emit8(0x0F);
        emit8(condition);
        emit8(0xC0);
    }

    void setConditionTo(std::uint8_t condition, std::uint8_t destination) {
        rex(false, 0, destination, destination >= 4);
        emit8(0x0F);
        emit8(condition);
        modrm(3, 0, destination);
        rex(true, destination, destination, destination >= 4);
        emit8(0x0F);
        emit8(0xB6);
        modrm(3, destination, destination);
    }

    std::size_t emitJump(std::uint8_t condition, const std::string& target) {
        X64Encoder encoder(code_);
        const std::size_t offset =
            encoder.emitJumpRel32Placeholder(condition);
        branchFixups_.push_back({offset, target});
        return offset;
    }

    void emitCall(const std::string& target) {
        X64Encoder encoder(code_);
        const std::size_t offset =
            encoder.emitCallRel32Placeholder();
        callFixups_.push_back({offset, target});
    }

    void emitImportCall(
        const std::string& name,
        const std::string& library = "KERNEL32.dll"
    ) {
        if (library == "zgraphics_runtime.dll") {
            usesGraphicsRuntime_ = true;
            usesZGraphicsRuntime_ = true;
        }
        if (objectMode_) {
            emitCall(name);
            return;
        }
        emit8(0xFF);
        emit8(0x15);
        const std::size_t offset = code_.size();
        emit32(0);
        importFixups_.push_back({offset, name, library});
    }

    void emitRuntimeFailure(
        const std::string& message,
        const zplus::ast::Location& location,
        const std::string& functionName
    ) {
        if (freestanding_) {
            emit8(0x0F);
            emit8(0x0B);
            return;
        }
        leaRip(RAX, addString(
            "error[E6001]: " + message +
                nativeRuntimeContext(location, functionName, module_)));
        storeGlobal(kPendingExceptionGlobal, RAX);
        emitExceptionDispatch(functionName);
    }

    static bool parseInteger(const std::string& text, std::int64_t& value) {
        if (text.empty()) return false;
        int base = 10;
        const char* begin = text.data();
        const char* end = begin + text.size();
        bool negative = false;
        if (*begin == '-') {
            negative = true;
            ++begin;
        } else if (*begin == '+') {
            ++begin;
        }
        if (begin == end) return false;
        if (end - begin > 2 && begin[0] == '0' &&
            (begin[1] == 'x' || begin[1] == 'X' ||
             begin[1] == 'b' || begin[1] == 'B')) {
            base = (begin[1] == 'b' || begin[1] == 'B') ? 2 : 16;
            begin += 2;
        }
        std::uint64_t unsignedValue = 0;
        const auto result = std::from_chars(begin, end, unsignedValue, base);
        if (result.ec != std::errc{} || result.ptr != end) return false;
        if (negative) {
            if (unsignedValue > (std::uint64_t{1} << 63)) return false;
            value = unsignedValue == (std::uint64_t{1} << 63)
                ? std::numeric_limits<std::int64_t>::min()
                : -static_cast<std::int64_t>(unsignedValue);
        } else {
            if (unsignedValue > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                return false;
            }
            value = static_cast<std::int64_t>(unsignedValue);
        }
        return true;
    }

    static bool parseUnsignedInteger(
        const std::string& text,
        std::uint64_t& value
    ) {
        if (text.empty() || text.front() == '-') return false;
        int base = 10;
        const char* begin = text.data();
        const char* end = begin + text.size();
        if (end - begin > 2 && begin[0] == '0' &&
            (begin[1] == 'x' || begin[1] == 'X' ||
             begin[1] == 'b' || begin[1] == 'B')) {
            base = (begin[1] == 'b' || begin[1] == 'B') ? 2 : 16;
            begin += 2;
        }
        const auto parsed = std::from_chars(begin, end, value, base);
        return parsed.ec == std::errc{} && parsed.ptr == end;
    }

    std::size_t addString(const std::string& value) {
        const auto found = stringOffsets_.find(value);
        if (found != stringOffsets_.end()) return found->second;
        while (data_.size() % alignof(std::uint64_t) != 0) {
            data_.emit8(0);
        }
        const std::size_t offset = data_.size();
        data_.emitBytes(reinterpret_cast<const std::uint8_t*>(value.data()), value.size());
        data_.emit8(0);
        stringOffsets_.emplace(value, offset);
        return offset;
    }

    std::int32_t slot(const std::string& name) const {
        const auto found = slots_.find(name);
        if (found == slots_.end()) {
            throw std::runtime_error("native backend: undefined IR value '" + name + "'");
        }
        return found->second;
    }

    void loadValue(const Value& value, std::uint8_t destination) {
        const bool fixedIntegerValue =
            value.kind == Value::Kind::Number && isInteger(value);
        if (fixedIntegerValue) {
            const TypeKind integerKind = integerType(value);
            if (zplus::semantic::isSignedIntegerType(integerKind)) {
                std::int64_t integer = 0;
                if (parseInteger(value.name, integer)) {
                    movImm(destination,
                           static_cast<std::uint64_t>(integer));
                    return;
                }
            } else {
                std::uint64_t integer = 0;
                if (parseUnsignedInteger(value.name, integer)) {
                    movImm(destination, integer);
                    return;
                }
            }
            if (value.name.find_first_of(".eE") != std::string::npos) {
                throw std::runtime_error(
                    "native backend: invalid integer literal '" +
                    value.name + "'");
            }
            if (integerKind != TypeKind::Int) {
                throw std::runtime_error(
                    "native backend: FIXED INTEGER LOAD rejected literal '" +
                    value.name + "' for type '" +
                    zplus::semantic::typeName(Type(integerKind)) + "'");
            }
        }
        if (const auto aggregate = aggregateStorage_.find(value.name);
            aggregate != aggregateStorage_.end()) {
            movLoad(destination, aggregate->second.addressSlot);
            return;
        }
        if (globalOffsets_.contains(value.name)) {
            loadGlobal(value.name, destination);
            return;
        }
        if (const auto allocated = xmmRegisters_.find(value.name);
            allocated != xmmRegisters_.end()) {
            gprMoveFromXmm(destination, allocated->second);
            return;
        }
        const auto found = slots_.find(value.name);
        if (found != slots_.end()) {
            movLoad(destination, found->second);
            return;
        }
        if (value.kind == Value::Kind::String || value.kind == Value::Kind::Character) {
            if (value.name.find('\0') != std::string::npos) {
                throw std::runtime_error("native backend does not support embedded NUL in strings");
            }
            leaRip(destination, addString(value.name));
            return;
        }
        if (value.kind == Value::Kind::Null) {
            movImm(destination, 0);
            return;
        }
        if (value.name == "true" || value.name == "True") {
            movImm(destination, 1);
            return;
        }
        if (value.name == "false" || value.name == "False" ||
            value.name == "null" || value.name == "Null") {
            movImm(destination, 0);
            return;
        }
        if (value.kind == Value::Kind::Number) {
            double number = 0.0;
            if (!zplus::numeric::parseLiteral(value.name, number)) {
                throw std::runtime_error(
                    "native backend: invalid numeric literal '" + value.name + "'");
            }
            movImm(destination, std::bit_cast<std::uint64_t>(number));
            return;
        }
        std::int64_t integer = 0;
        if (parseInteger(value.name, integer)) {
            movImm(destination, static_cast<std::uint64_t>(integer));
            return;
        }
        if (value.kind == Value::Kind::Boolean) {
            movImm(destination, value.name == "true" || value.name == "True" ? 1 : 0);
            return;
        }
        if (value.kind == Value::Kind::Number) {
            throw std::runtime_error("native backend: unsupported integer literal '" + value.name + "'");
        }
        if (value.kind == Value::Kind::Identifier) {
            throw std::runtime_error("native backend: undefined IR value '" + value.name + "'");
        }
        throw std::runtime_error("native backend: untyped IR value '" + value.name + "'");
    }

    void loadValueAsInteger(
        const Value& value,
        std::uint8_t destination,
        TypeKind integerKind
    ) {
        if (value.kind == Value::Kind::Number &&
            zplus::semantic::isIntegerType(integerKind)) {
            if (zplus::semantic::isSignedIntegerType(integerKind)) {
                std::int64_t integer = 0;
                if (parseInteger(value.name, integer)) {
                    movImm(destination,
                           static_cast<std::uint64_t>(integer));
                    return;
                }
            } else {
                std::uint64_t integer = 0;
                if (parseUnsignedInteger(value.name, integer)) {
                    movImm(destination, integer);
                    return;
                }
            }
        }
        loadValue(value, destination);
    }

    bool isStringValue(const Value& value) const {
        const std::string type = inferredType(value);
        return type == "string" || type == "char" || type == "character";
    }

    std::pair<const zplus::ir::StructType*, std::size_t> structField(
        const Value& object,
        const Value& fieldName
    ) const {
        const auto* structure =
            module_.findStructType(inferredType(object));
        if (!structure) {
            throw std::runtime_error(
                "native backend: member access requires a known struct type");
        }
        const auto field = std::find_if(
            structure->fields.begin(), structure->fields.end(),
            [&fieldName](const auto& candidate) {
                return candidate.name == fieldName.name;
            });
        if (field == structure->fields.end()) {
            throw std::runtime_error(
                "native backend: struct '" + structure->name +
                "' has no field '" + fieldName.name + "'");
        }
        return {structure, static_cast<std::size_t>(
                               std::distance(structure->fields.begin(), field))};
    }

    std::string inferredType(const Value& value) const {
        if (zplus::semantic::isIntegerType(value.type.kind)) {
            return zplus::semantic::typeName(value.type);
        }
        if (value.kind == Value::Kind::String ||
            value.kind == Value::Kind::Character) {
            return "string";
        }
        if (value.kind == Value::Kind::Number) return "number";
        if (value.kind == Value::Kind::Boolean) return "bool";
        if (value.kind == Value::Kind::Null) return "null";
        if (const auto found = valueTypes_.find(value.name);
            found != valueTypes_.end()) {
            return found->second;
        }
        if (const auto found = globalTypes_.find(value.name);
            found != globalTypes_.end()) {
            return found->second;
        }
        return {};
    }

    static std::string arrayElementType(const std::string& type) {
        if (type.size() > 2 && type.ends_with("[]")) {
            return type.substr(0, type.size() - 2);
        }
        return {};
    }

    bool setInferredType(const std::string& name, const std::string& type) {
        if (name.empty() || type.empty()) return false;
        auto& current = valueTypes_[name];
        if (current == type) return false;
        if (!current.empty() && current != "unknown") return false;
        current = type;
        return true;
    }

    void normalizeIntegerRegister(
        zplus::semantic::TypeKind type,
        std::uint8_t reg
    ) {
        const unsigned width = zplus::semantic::integerWidthBits(type);
        if (width == 0 || width == 64) return;
        if (zplus::semantic::isSignedIntegerType(type)) {
            const std::uint8_t shift =
                static_cast<std::uint8_t>(64 - width);
            rex(true, 4, reg);
            emit8(0xC1);
            modrm(3, 4, reg);
            emit8(shift);
            rex(true, 7, reg);
            emit8(0xC1);
            modrm(3, 7, reg);
            emit8(shift);
        } else {
            const std::uint64_t mask =
                (std::uint64_t{1} << width) - 1;
            const std::uint8_t scratch = reg == R10 ? R11 : R10;
            movImm(scratch, mask);
            binary(0x21, reg, scratch);
        }
    }

    std::size_t pointerElementSize(const zplus::semantic::Type& pointer) const {
        if (pointer.kind != TypeKind::Pointer || !pointer.elementType) {
            throw std::runtime_error(
                "native backend: pointer arithmetic requires a typed pointer");
        }
        try {
            return zplus::ir::MemoryLayoutCalculator(module_).sizeOf(
                *pointer.elementType);
        } catch (const std::exception& exception) {
            throw std::runtime_error(
                "native backend: invalid pointer pointee layout: " +
                std::string(exception.what()));
        }
    }

    void storeResult(const Instruction& instruction, std::uint8_t source = RAX) {
        if (!instruction.result.empty()) {
            normalizeIntegerRegister(instruction.resultType.kind, source);
            movStore(slot(instruction.result), source);
        }
    }

    void storeNumericCallResult(const Instruction& instruction) {
        if (!instruction.result.empty()) {
            gprMoveFromXmm(RAX, 0);
            storeResult(instruction);
        }
    }

    void requireOperands(const Instruction& instruction, std::size_t count) const {
        if (instruction.operands.size() < count) {
            throw std::runtime_error("native backend: IR opcode '" +
                                     std::string(zplus::ir::opcodeToString(instruction.opcode())) +
                                     "' has too few operands");
        }
    }

    std::vector<std::uint8_t> argumentRegisters() const {
        return windowsAbi_
            ? std::vector<std::uint8_t>{RCX, RDX, R8, R9}
            : std::vector<std::uint8_t>{RDI, RSI, RDX, RCX, R8, R9};
    }

    static std::vector<SystemVArgumentLocation> systemVArgumentLocations(
        const std::vector<bool>& floatingPointArguments
    ) {
        std::vector<SystemVArgumentLocation> locations;
        locations.reserve(floatingPointArguments.size());
        std::size_t integerIndex = 0;
        std::size_t floatIndex = 0;
        std::size_t stackIndex = 0;
        for (const bool floatingPoint : floatingPointArguments) {
            SystemVArgumentLocation location;
            location.floatingPoint = floatingPoint;
            if (floatingPoint && floatIndex < 8) {
                location.registerIndex = static_cast<std::uint8_t>(floatIndex++);
            } else if (!floatingPoint && integerIndex < 6) {
                location.registerIndex = static_cast<std::uint8_t>(integerIndex++);
            } else {
                location.onStack = true;
                location.stackIndex = stackIndex++;
            }
            locations.push_back(location);
        }
        return locations;
    }

    SystemVAggregateClassification classifySystemVAggregate(
        const Type& type
    ) const {
        const zplus::ir::MemoryLayoutCalculator layout(module_);
        SystemVAggregateClassification classification;
        classification.size = layout.sizeOf(type);
        classification.alignment = layout.alignOf(type);
        if (classification.size > 16 || classification.alignment > 16) {
            classification.memory = true;
            return classification;
        }
        const std::size_t eightbyteCount =
            (classification.size + 7) / 8;
        classification.eightbytes.assign(
            eightbyteCount, SystemVEightbyteClass::NoClass);
        bool unaligned = false;
        const auto mark = [&](std::size_t offset, std::size_t size,
                              SystemVEightbyteClass value) {
            for (std::size_t byte = offset; byte < offset + size; ++byte) {
                const std::size_t index = byte / 8;
                if (index >= classification.eightbytes.size()) {
                    unaligned = true;
                    return;
                }
                auto& current = classification.eightbytes[index];
                if (current == SystemVEightbyteClass::NoClass) {
                    current = value;
                } else if (current == SystemVEightbyteClass::Integer ||
                           value == SystemVEightbyteClass::Integer) {
                    current = SystemVEightbyteClass::Integer;
                } else {
                    current = SystemVEightbyteClass::Sse;
                }
            }
        };
        const auto visit = [&](auto&& self, const Type& current,
                               std::size_t base) -> void {
            using zplus::semantic::TypeKind;
            if (unaligned) return;
            if (current.kind == TypeKind::Array &&
                current.fixedArrayLength && current.elementType) {
                const std::size_t elementSize =
                    layout.sizeOf(*current.elementType);
                const std::size_t elementAlignment =
                    layout.alignOf(*current.elementType);
                if (elementAlignment > 1 && base % elementAlignment != 0) {
                    unaligned = true;
                    return;
                }
                for (std::size_t index = 0;
                     index < *current.fixedArrayLength; ++index) {
                    self(self, *current.elementType,
                         base + index * elementSize);
                }
                return;
            }
            if (current.kind == TypeKind::Custom) {
                const zplus::ir::StructType* structure =
                    module_.findStructType(current.name);
                if (!structure || !structure->nativeLayout) {
                    unaligned = true;
                    return;
                }
                zplus::semantic::TypeSubstitution substitutions;
                for (std::size_t index = 0;
                     index < structure->genericParameters.size() &&
                     index < current.arguments.size(); ++index) {
                    substitutions.emplace(
                        structure->genericParameters[index].id,
                        current.arguments[index]);
                }
                const auto aggregateLayout = layout.layoutOf(current);
                for (std::size_t index = 0;
                     index < structure->fields.size(); ++index) {
                    const Type fieldType = substitutions.empty()
                        ? structure->fields[index].type
                        : zplus::semantic::substitute(
                              structure->fields[index].type, substitutions);
                    const std::size_t fieldOffset =
                        base + aggregateLayout.fieldOffsets[index];
                    const std::size_t fieldAlignment =
                        aggregateLayout.fieldAlignments[index];
                    if (fieldAlignment > 1 &&
                        fieldOffset % fieldAlignment != 0) {
                        unaligned = true;
                        return;
                    }
                    self(self, fieldType, fieldOffset);
                }
                return;
            }
            const std::size_t size = layout.sizeOf(current);
            if (size == 0) return;
            const std::size_t alignment = layout.alignOf(current);
            if (alignment > 1 && base % alignment != 0) {
                unaligned = true;
                return;
            }
            const SystemVEightbyteClass value =
                current.kind == TypeKind::Number
                    ? SystemVEightbyteClass::Sse
                    : SystemVEightbyteClass::Integer;
            mark(base, size, value);
        };
        visit(visit, type, 0);
        if (unaligned) {
            classification.memory = true;
            classification.eightbytes.clear();
            return classification;
        }
        for (auto& value : classification.eightbytes) {
            if (value == SystemVEightbyteClass::NoClass) {
                value = SystemVEightbyteClass::Integer;
            }
        }
        return classification;
    }

    SystemVCallPlan systemVCallPlan(
        const std::vector<Type>& parameterTypes,
        bool hiddenReturnPointer
    ) const {
        SystemVCallPlan plan;
        plan.hiddenReturnPointer = hiddenReturnPointer;
        std::size_t integerIndex = hiddenReturnPointer ? 1 : 0;
        std::size_t floatIndex = 0;
        std::size_t stackCursor = 0;
        const zplus::ir::MemoryLayoutCalculator layout(module_);
        for (const Type& type : parameterTypes) {
            SystemVPlannedArgument argument;
            argument.aggregate = isNativeAggregateType(type);
            if (argument.aggregate) {
                const auto classification = classifySystemVAggregate(type);
                std::size_t integerNeeded = 0;
                std::size_t floatNeeded = 0;
                if (!classification.memory) {
                    for (const auto eightbyte : classification.eightbytes) {
                        if (eightbyte == SystemVEightbyteClass::Sse) {
                            ++floatNeeded;
                        } else {
                            ++integerNeeded;
                        }
                    }
                }
                if (classification.memory ||
                    integerIndex + integerNeeded > 6 ||
                    floatIndex + floatNeeded > 8) {
                    argument.onStack = true;
                    argument.stackSize = alignTo(classification.size, 8);
                    const std::size_t stackAlignment = std::min<std::size_t>(
                        16, std::max<std::size_t>(8, classification.alignment));
                    stackCursor = alignTo(stackCursor, stackAlignment);
                    argument.stackOffset = stackCursor;
                    stackCursor += argument.stackSize;
                } else {
                    std::size_t offset = 0;
                    for (const auto eightbyte : classification.eightbytes) {
                        const std::size_t pieceSize = std::min<std::size_t>(
                            8, classification.size - offset);
                        SystemVAggregatePiece piece;
                        piece.classification = eightbyte;
                        piece.byteOffset = offset;
                        piece.byteSize = pieceSize;
                        piece.registerIndex = static_cast<std::uint8_t>(
                            eightbyte == SystemVEightbyteClass::Sse
                                ? floatIndex++
                                : integerIndex++);
                        argument.pieces.push_back(piece);
                        offset += pieceSize;
                    }
                }
            } else {
                argument.floatingPoint =
                    isType(type, TypeKind::Number);
                if (argument.floatingPoint && floatIndex < 8) {
                    argument.registerIndex =
                        static_cast<std::uint8_t>(floatIndex++);
                } else if (!argument.floatingPoint && integerIndex < 6) {
                    argument.registerIndex =
                        static_cast<std::uint8_t>(integerIndex++);
                } else {
                    argument.onStack = true;
                    argument.stackSize = 8;
                    argument.stackOffset = stackCursor;
                    stackCursor += 8;
                }
            }
            plan.arguments.push_back(std::move(argument));
        }
        plan.stackSize = alignTo(stackCursor, 16);
        return plan;
    }

    bool windowsAggregateIndirect(const Type& type) const {
        if (!isNativeAggregateType(type)) return false;
        const zplus::ir::MemoryLayoutCalculator layout(module_);
        const std::size_t size = layout.sizeOf(type);
        const std::size_t alignment = layout.alignOf(type);
        if (size > 8 || alignment > 8) return true;
        const auto containsFixedArray = [&](const Type& current,
                                            auto&& self) -> bool {
            if (current.kind == TypeKind::Array &&
                current.fixedArrayLength.has_value()) {
                return true;
            }
            if (current.kind == TypeKind::Custom) {
                const zplus::ir::StructType* structure =
                    module_.findStructType(current.name);
                if (!structure) return false;
                if (structure->packed) return true;
                zplus::semantic::TypeSubstitution substitutions;
                for (std::size_t index = 0;
                     index < structure->genericParameters.size() &&
                     index < current.arguments.size(); ++index) {
                    substitutions.emplace(
                        structure->genericParameters[index].id,
                        current.arguments[index]);
                }
                for (const auto& field : structure->fields) {
                    const Type fieldType = substitutions.empty()
                        ? field.type
                        : zplus::semantic::substitute(field.type, substitutions);
                    if (self(fieldType, self)) return true;
                }
            }
            if (current.elementType &&
                self(*current.elementType, self)) {
                return true;
            }
            return false;
        };
        return containsFixedArray(type, containsFixedArray);
    }

    bool aggregateReturnUsesHiddenPointer(const Type& type) const {
        if (!isNativeAggregateType(type)) return false;
        if (windowsAbi_) {
            return windowsAggregateIndirect(type);
        }
        return classifySystemVAggregate(type).memory;
    }

    bool callArgumentIsNumber(
        const Instruction& instruction,
        std::size_t argumentIndex
    ) const {
        if (!instruction.operands.empty()) {
            if (const Function* target =
                    module_.findFunction(instruction.operands[0].name);
                target && argumentIndex < target->parameters.size()) {
                return isType(target->parameters[argumentIndex].type, TypeKind::Number);
            }
        }
        const Value& value = instruction.operands[argumentIndex + 1];
        return isType(value.type, TypeKind::Number) || isNumeric(value);
    }

    bool emitWriteCall(
        const Instruction& instruction,
        const std::string& functionName
    ) {
        requireOperands(instruction, 2);
        const std::string& callee = instruction.operands[0].name;
        if (callee != "say" && callee != "printz" && callee != "printm") {
            return false;
        }
        if (objectMode_ && windowsAbi_ &&
            instruction.operands.size() == 2 &&
            instruction.operands[1].kind == Value::Kind::String) {
            const std::string& text =
                instruction.operands[1].name;
            leaRip(RDX, addString(text));
            movImm(RCX, static_cast<std::uint32_t>(0xFFFFFFF5ULL));
            movImm(R8, static_cast<std::int32_t>(text.size()));
            movStore(-48, RDX);
            movImm(RCX, static_cast<std::uint32_t>(0xFFFFFFF5ULL));
            emitImportCall("GetStdHandle");
            movReg(RCX, RAX);
            movLoad(RDX, -48);
            movImm(R8, static_cast<std::int32_t>(text.size()));
            leaRbp(R9, -48);
            movStoreRsp32Zero();
            emitImportCall("WriteFile");
            if (callee == "say") {
                movImm(RCX, static_cast<std::uint32_t>(0xFFFFFFF5ULL));
                emitImportCall("GetStdHandle");
                movReg(RCX, RAX);
                leaRip(RDX, addString("\n"));
                movImm(R8, 1);
                leaRbp(R9, -48);
                movStoreRsp32Zero();
                emitImportCall("WriteFile");
            }
            if (!instruction.result.empty()) {
                movImm(RAX, 0);
                storeResult(instruction);
            }
            return true;
        }
        bool hasNumericArgument = false;
        for (std::size_t index = 1; index < instruction.operands.size(); ++index) {
            if (isNumericArgument(instruction.operands[index])) {
                hasNumericArgument = true;
            }
        }
        if (hasNumericArgument) {
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
        }
        for (std::size_t index = 1; index < instruction.operands.size(); ++index) {
            const Value& value = instruction.operands[index];
            const std::uint8_t argument = windowsAbi_ ? RCX : RDI;
            if (isNumeric(value) || isInteger(value)) {
                if (windowsAbi_) {
                    loadValue(value, RCX);
                    emitImportCall(
                        isInteger(value)
                            ? (isUnsignedInteger(value)
                                   ? "zpg_unsignedIntegerText"
                                   : "zpg_integerText")
                            : "zpg_numberText",
                        "zgraphics_runtime.dll");
                    movReg(RCX, RAX);
                    emitImportCall("zpg_stringData", "zgraphics_runtime.dll");
                    movReg(argument, RAX);
                    usesManagedMemory_ = true;
                    usesZGraphicsRuntime_ = true;
                } else {
                    loadValue(value, RDI);
                    emitImportCall(
                        isInteger(value)
                            ? (isUnsignedInteger(value)
                                   ? "zpi_unsigned_integer_text"
                                   : "zpi_integer_text")
                            : "zpi_number_text",
                        "libzplus_input_runtime.so");
                    movReg(RDI, RAX);
                    usesInputRuntime_ = true;
                }
            } else if (isStringValue(value)) {
                loadValue(value, argument);
                if (usesManagedMemory_) {
                    emitNativeStringDataCall();
                    movReg(argument, RAX);
                }
            } else if (inferredType(value) == "bool" ||
                       inferredType(value) == "boolean") {
                const std::string falseLabel =
                    "__write_bool_false_" + std::to_string(uniqueLabel_++);
                const std::string doneLabel =
                    "__write_bool_done_" + std::to_string(uniqueLabel_++);
                loadValue(value, RAX);
                testRax();
                emitJump(0x84, falseLabel);
                leaRip(argument, addString("true"));
                emitJump(0xFF, doneLabel);
                localLabels_[falseLabel] = code_.size();
                leaRip(argument, addString("false"));
                localLabels_[doneLabel] = code_.size();
            } else {
                std::string sourceLocation;
                if (!instruction.location.sourceFile.empty()) {
                    sourceLocation = " at " + instruction.location.sourceFile;
                    if (instruction.location.line > 0) {
                        sourceLocation += ":" + std::to_string(instruction.location.line);
                        if (instruction.location.column > 0) {
                            sourceLocation += ":" + std::to_string(instruction.location.column);
                        }
                    }
                }
                throw std::runtime_error(
                    "native backend supports string, numeric, and boolean arguments only for '" + callee +
                    "'; received '" + value.name + "' with type '" +
                    inferredType(value) + "' in function '" + functionName + "'" +
                    sourceLocation);
            }
            const bool appendNewline =
                callee == "say" && index + 1 == instruction.operands.size();
            movImm(windowsAbi_ ? RDX : RSI, appendNewline ? 1 : 0);
            emitCall("__zp_write");
        }
        if (!instruction.result.empty()) {
            movImm(RAX, 0);
            storeResult(instruction);
        }
        return true;
    }

    void emitNativeStringDataCall() {
        if (windowsAbi_) {
            emitImportCall("zpg_stringData", "zgraphics_runtime.dll");
        } else {
            emitImportCall("zpi_string_data", "libzplus_input_runtime.so");
        }
    }

    bool emitFreestandingIntrinsic(
        const Instruction& instruction,
        const std::string& callee
    ) {
        if (freestanding_ &&
            (callee == "__zp_raw_alloc" || callee == "__zp_raw_free" ||
             callee == "__zp_raw_realloc" ||
             callee == "__zp_raw_aligned_alloc")) {
            throw std::runtime_error(
                "native backend: hosted raw allocation is unavailable for "
                "x86_64-freestanding; use a caller-provided memory region");
        }
        const bool privileged =
            callee == "__zp_halt" ||
            callee == "__zp_cli" ||
            callee == "__zp_sti" ||
            callee == "__zp_invlpg" ||
            callee.rfind("__zp_port_", 0) == 0;
        if (privileged && !freestanding_) {
            throw std::runtime_error(
                "native backend: privileged intrinsic '" + callee +
                "' requires the x86-64 freestanding target");
        }
        if (callee == "__zp_halt") {
            emit8(0xF4);
            return true;
        }
        if (callee == "__zp_cli") {
            emit8(0xFA);
            return true;
        }
        if (callee == "__zp_sti") {
            emit8(0xFB);
            return true;
        }
        if (callee == "__zp_mfence") {
            emit8(0x0F); emit8(0xAE); emit8(0xF0);
            return true;
        }
        if (callee == "__zp_lfence") {
            emit8(0x0F); emit8(0xAE); emit8(0xE8);
            return true;
        }
        if (callee == "__zp_sfence") {
            emit8(0x0F); emit8(0xAE); emit8(0xF8);
            return true;
        }
        if (callee == "__zp_rdtsc") {
            emit8(0x0F); emit8(0x31);
            emit8(0x48); emit8(0xC1); modrm(3, RDX, RDX); emit8(32);
            emit8(0x48); emit8(0x09); modrm(3, RDX, RAX);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_ptr_to_usize" ||
            callee == "__zp_ptr_from_usize") {
            requireOperands(instruction, 2);
            loadValue(instruction.operands[1], RAX);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_invlpg") {
            requireOperands(instruction, 2);
            loadValue(instruction.operands[1], RAX);
            emit8(0x0F); emit8(0x01); modrm(0, 7, RAX);
            return true;
        }
        if (callee.rfind("__zp_port_", 0) == 0) {
            requireOperands(instruction, instruction.operands.size());
            if (callee == "__zp_port_in_u8" ||
                callee == "__zp_port_in_u16" ||
                callee == "__zp_port_in_u32") {
                std::int64_t port = 0;
                if (parseInteger(instruction.operands[1].name, port)) {
                    movImm(RDX, static_cast<std::uint64_t>(port));
                } else {
                    loadValue(instruction.operands[1], RDX);
                }
                if (callee == "__zp_port_in_u8") emit8(0xEC);
                if (callee == "__zp_port_in_u16") {
                    emit8(0x66); emit8(0xED);
                }
                if (callee == "__zp_port_in_u32") emit8(0xED);
                storeResult(instruction);
                return true;
            }
            std::int64_t port = 0;
            if (parseInteger(instruction.operands[1].name, port)) {
                movImm(RDX, static_cast<std::uint64_t>(port));
            } else {
                loadValue(instruction.operands[1], RDX);
            }
            std::int64_t value = 0;
            if (parseInteger(instruction.operands[2].name, value)) {
                movImm(RAX, static_cast<std::uint64_t>(value));
            } else {
                loadValue(instruction.operands[2], RAX);
            }
            if (callee == "__zp_port_out_u8") emit8(0xEE);
            if (callee == "__zp_port_out_u16") {
                emit8(0x66); emit8(0xEF);
            }
            if (callee == "__zp_port_out_u32") emit8(0xEF);
            return true;
        }
        if (callee.rfind("__zp_volatile_load_", 0) == 0) {
            requireOperands(instruction, 2);
            std::int64_t address = 0;
            if (parseInteger(instruction.operands[1].name, address)) {
                movImm(RAX, static_cast<std::uint64_t>(address));
            } else {
                loadValue(instruction.operands[1], RAX);
            }
            if (callee.ends_with("_u8")) {
                emit8(0x8A); modrm(0, RAX, RAX);
            } else if (callee.ends_with("_u16")) {
                emit8(0x66); emit8(0x8B); modrm(0, RAX, RAX);
            } else if (callee.ends_with("_u32")) {
                emit8(0x8B); modrm(0, RAX, RAX);
            } else {
                emit8(0x48); emit8(0x8B); modrm(0, RAX, RAX);
            }
            storeResult(instruction);
            return true;
        }
        if (callee.rfind("__zp_volatile_store_", 0) == 0) {
            requireOperands(instruction, 3);
            std::int64_t address = 0;
            if (parseInteger(instruction.operands[1].name, address)) {
                movImm(RAX, static_cast<std::uint64_t>(address));
            } else {
                loadValue(instruction.operands[1], RAX);
            }
            std::int64_t value = 0;
            if (parseInteger(instruction.operands[2].name, value)) {
                movImm(RDX, static_cast<std::uint64_t>(value));
            } else {
                loadValue(instruction.operands[2], RDX);
            }
            if (callee.ends_with("_u8")) {
                emit8(0x88); modrm(0, RDX, RAX);
            } else if (callee.ends_with("_u16")) {
                emit8(0x66); emit8(0x89); modrm(0, RDX, RAX);
            } else if (callee.ends_with("_u32")) {
                emit8(0x89); modrm(0, RDX, RAX);
            } else {
                emit8(0x48); emit8(0x89); modrm(0, RDX, RAX);
            }
            return true;
        }
        if (callee == "__zp_atomic_exchange_u64") {
            requireOperands(instruction, 4);
            loadValue(instruction.operands[1], R11);
            loadValue(instruction.operands[2], RAX);
            emit8(0x49); emit8(0x87); modrm(0, RAX, R11);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_atomic_load_u64") {
            requireOperands(instruction, 3);
            loadValue(instruction.operands[1], R11);
            emit8(0x0F); emit8(0xAE); emit8(0xF0);
            emit8(0x49); emit8(0x8B); modrm(0, RAX, R11);
            emit8(0x0F); emit8(0xAE); emit8(0xF0);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_atomic_store_u64") {
            requireOperands(instruction, 4);
            loadValue(instruction.operands[1], R11);
            loadValue(instruction.operands[2], RAX);
            emit8(0x49); emit8(0x87); modrm(0, RAX, R11);
            return true;
        }
        if (callee == "__zp_atomic_compare_exchange_u64") {
            requireOperands(instruction, 6);
            loadValue(instruction.operands[1], R11);
            loadValue(instruction.operands[2], R10);
            emit8(0x49); emit8(0x8B); modrm(0, RAX, R10);
            loadValue(instruction.operands[3], RDX);
            emit8(0xF0); emit8(0x49); emit8(0x0F); emit8(0xB1);
            modrm(0, RDX, R11);
            emit8(0x49); emit8(0x89); modrm(0, RAX, R10);
            emit8(0x0F); emit8(0x94); emit8(0xC0);
            emit8(0x0F); emit8(0xB6); emit8(0xC0);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_atomic_fetch_add_u64" ||
            callee == "__zp_atomic_fetch_sub_u64") {
            requireOperands(instruction, 4);
            loadValue(instruction.operands[1], R11);
            loadValue(instruction.operands[2], RDX);
            if (callee == "__zp_atomic_fetch_sub_u64") {
                emit8(0x48); emit8(0xF7); modrm(3, 3, RDX);
            }
            emit8(0xF0); emit8(0x49); emit8(0x0F); emit8(0xC1);
            modrm(0, RDX, R11);
            movReg(RAX, RDX);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_atomic_fetch_and_u64" ||
            callee == "__zp_atomic_fetch_or_u64" ||
            callee == "__zp_atomic_fetch_xor_u64") {
            requireOperands(instruction, 4);
            const std::string retryLabel =
                "__atomic_fetch_retry_" + std::to_string(uniqueLabel_++);
            loadValue(instruction.operands[1], R11);
            loadValue(instruction.operands[2], RDX);
            emit8(0x49); emit8(0x8B); modrm(0, RAX, R11);
            localLabels_[retryLabel] = code_.size();
            movReg(R10, RAX);
            const std::uint8_t opcode =
                callee == "__zp_atomic_fetch_and_u64" ? 0x21 :
                callee == "__zp_atomic_fetch_or_u64" ? 0x09 : 0x31;
            binary(opcode, R10, RDX);
            emit8(0xF0); rex(true, R10, R11); emit8(0x0F); emit8(0xB1);
            modrm(0, R10, R11);
            emitJump(0x85, retryLabel);
            storeResult(instruction);
            return true;
        }
        if (callee == "__zp_memcmp") {
            requireOperands(instruction, 4);
            const std::string loopLabel =
                "__memcmp_loop_" + std::to_string(uniqueLabel_++);
            const std::string equalLabel =
                "__memcmp_equal_" + std::to_string(uniqueLabel_++);
            const std::string mismatchLabel =
                "__memcmp_mismatch_" + std::to_string(uniqueLabel_++);
            const std::string doneLabel =
                "__memcmp_done_" + std::to_string(uniqueLabel_++);
            // RDI and RSI are nonvolatile under the Microsoft x64 ABI.
            emit8(0x57);
            emit8(0x56);
            loadValue(instruction.operands[1], RDI);
            loadValue(instruction.operands[2], RSI);
            loadValue(instruction.operands[3], RCX);
            testRegister(RCX);
            emitJump(0x84, equalLabel);
            localLabels_[loopLabel] = code_.size();
            emit8(0x0F); emit8(0xB6); modrm(0, RAX, RDI);
            emit8(0x0F); emit8(0xB6); modrm(0, RDX, RSI);
            cmp(RAX, RDX);
            emitJump(0x85, mismatchLabel);
            emit8(0x48); emit8(0xFF); modrm(3, 0, RDI);
            emit8(0x48); emit8(0xFF); modrm(3, 0, RSI);
            emit8(0x48); emit8(0xFF); modrm(3, 1, RCX);
            emitJump(0x85, loopLabel);
            localLabels_[equalLabel] = code_.size();
            movImm(RAX, 0);
            emitJump(0xFF, doneLabel);
            localLabels_[mismatchLabel] = code_.size();
            binary(0x29, RAX, RDX);
            localLabels_[doneLabel] = code_.size();
            storeResult(instruction);
            emit8(0x5E);
            emit8(0x5F);
            return true;
        }
        if (callee == "__zp_memcpy" || callee == "__zp_memmove") {
            requireOperands(instruction, 4);
            const std::string forwardLabel =
                "__memory_forward_" + std::to_string(uniqueLabel_++);
            const std::string doneLabel =
                "__memory_copy_done_" + std::to_string(uniqueLabel_++);
            // The string instructions use RDI and RSI, which Windows callers
            // expect this function to preserve.
            emit8(0x57);
            emit8(0x56);
            loadValue(instruction.operands[1], RDI);
            loadValue(instruction.operands[2], RSI);
            loadValue(instruction.operands[3], RCX);
            movReg(R10, RDI);
            if (callee == "__zp_memmove") {
                cmp(RDI, RSI);
                emitJump(0x86, forwardLabel);
                movReg(R8, RSI);
                binary(0x01, R8, RCX);
                cmp(RDI, R8);
                emitJump(0x83, forwardLabel);
                binary(0x01, RDI, RCX);
                binary(0x01, RSI, RCX);
                emit8(0x48); emit8(0xFF); modrm(3, 1, RDI);
                emit8(0x48); emit8(0xFF); modrm(3, 1, RSI);
                emit8(0xFD);
                emit8(0xF3); emit8(0xA4);
                emit8(0xFC);
                emitJump(0xFF, doneLabel);
                localLabels_[forwardLabel] = code_.size();
            }
            emit8(0xFC);
            emit8(0xF3); emit8(0xA4);
            localLabels_[doneLabel] = code_.size();
            movReg(RAX, R10);
            storeResult(instruction);
            emit8(0x5E);
            emit8(0x5F);
            return true;
        }
        if (callee == "__zp_memset") {
            requireOperands(instruction, 4);
            emit8(0x57);
            loadValue(instruction.operands[1], RDI);
            loadValue(instruction.operands[2], RAX);
            loadValue(instruction.operands[3], RCX);
            movReg(R10, RDI);
            emit8(0xFC);
            emit8(0xF3); emit8(0xAA);
            movReg(RAX, R10);
            storeResult(instruction);
            emit8(0x5F);
            return true;
        }
        return false;
    }

    static std::uint8_t inlineAsmRegisterForIndex(std::size_t index) {
        static constexpr std::uint8_t registers[] = {R10, R11, R12, R13, R14, R15};
        if (index >= sizeof(registers) / sizeof(registers[0])) {
            throw std::runtime_error(
                "native backend: inline assembly supports at most six input operands");
        }
        return registers[index];
    }

    static std::uint8_t inlineAsmNamedRegister(const std::string& name) {
        if (name == "rax") return RAX;
        if (name == "rcx") return RCX;
        if (name == "rdx") return RDX;
        if (name == "rbx") return RBX;
        if (name == "rbp") return RBP;
        if (name == "rsi") return RSI;
        if (name == "rdi") return RDI;
        if (name == "r8") return R8;
        if (name == "r9") return R9;
        if (name == "r10") return R10;
        if (name == "r11") return R11;
        if (name == "r12") return R12;
        if (name == "r13") return R13;
        if (name == "r14") return R14;
        if (name == "r15") return R15;
        throw std::runtime_error(
            "native backend: unsupported inline assembly clobber '" + name + "'");
    }

    void pushInlineAsmRegister(std::uint8_t reg) {
        if (reg >= R8) emit8(0x41);
        emit8(static_cast<std::uint8_t>(0x50 + (reg & 7)));
    }

    void popInlineAsmRegister(std::uint8_t reg) {
        if (reg >= R8) emit8(0x41);
        emit8(static_cast<std::uint8_t>(0x58 + (reg & 7)));
    }

    void emitInlineAsm(const Instruction& instruction) {
        if (instruction.operands.size() < 2) {
            throw std::runtime_error(
                "native backend: __zp_asm requires a template");
        }
        const Value& templateValue = instruction.operands[1];
        if (templateValue.kind != Value::Kind::String ||
            templateValue.name.empty()) {
            throw std::runtime_error(
                "native backend: __zp_asm template must be a string literal");
        }

        std::vector<const Value*> inputs;
        std::vector<const Value*> outputs;
        std::vector<std::uint8_t> clobbers;
        bool memoryClobber = false;

        std::size_t index = 2;
        while (index < instruction.operands.size()) {
            const Value& constraintValue = instruction.operands[index];
            if (constraintValue.kind != Value::Kind::String) {
                throw std::runtime_error(
                    "native backend: malformed inline assembly constraint");
            }
            const std::string& constraint = constraintValue.name;
            if (constraint.rfind("clobber:", 0) == 0) {
                const std::string clobber = constraint.substr(8);
                if (clobber == "memory") {
                    memoryClobber = true;
                } else {
                    clobbers.push_back(inlineAsmNamedRegister(clobber));
                }
                ++index;
                continue;
            }
            if (index + 1 >= instruction.operands.size()) {
                throw std::runtime_error(
                    "native backend: inline assembly constraint '" +
                    constraint + "' requires an operand");
            }
            const Value* operand = &instruction.operands[index + 1];
            if (constraint == "=r" || constraint == "=m") {
                if (outputs.size() >= 2 && constraint == "=r") {
                    throw std::runtime_error(
                        "native backend: inline assembly supports at most two register outputs");
                }
                outputs.push_back(operand);
            } else if (constraint == "r" || constraint == "m" ||
                       constraint == "i") {
                inputs.push_back(operand);
            } else {
                throw std::runtime_error(
                    "native backend: unsupported inline assembly constraint '" +
                    constraint + "'");
            }
            index += 2;
        }

        std::sort(clobbers.begin(), clobbers.end());
        clobbers.erase(std::unique(clobbers.begin(), clobbers.end()),
                       clobbers.end());
        for (const std::uint8_t clobber : clobbers) {
            pushInlineAsmRegister(clobber);
        }
        pushInlineAsmRegister(R11);
        pushInlineAsmRegister(R12);

        for (std::size_t i = 0; i < outputs.size(); ++i) {
            loadValue(*outputs[i], R11);
            const std::uint8_t resultRegister = i == 0 ? RAX : RDX;
            rex(true, resultRegister, R11);
            emit8(0x8B);
            modrm(0, resultRegister, R11);
        }

        for (std::size_t i = 0; i < inputs.size(); ++i) {
            loadValue(*inputs[i], inlineAsmRegisterForIndex(i));
        }

        std::string templateText = templateValue.name;
        std::transform(templateText.begin(), templateText.end(),
                       templateText.begin(), [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        std::istringstream stream(templateText);
        std::string instructionName;
        stream >> instructionName;
        std::string operandsText;
        std::getline(stream, operandsText);
        operandsText.erase(0, operandsText.find_first_not_of(" \t"));

        auto placeholder = [](const std::string& operand) {
            if (operand.size() == 2 &&
                operand[0] == '%' &&
                operand[1] >= '0' && operand[1] <= '9') {
                return operand[1] - '0';
            }
            return -1;
        };
        std::vector<std::string> operandStrings;
        std::size_t comma = operandsText.find(',');
        if (comma == std::string::npos) {
            if (!operandsText.empty()) operandStrings.push_back(operandsText);
        } else {
            operandStrings.push_back(operandsText.substr(0, comma));
            operandStrings.push_back(operandsText.substr(comma + 1));
        }
        for (auto& operand : operandStrings) {
            operand.erase(0, operand.find_first_not_of(" \t"));
            operand.erase(operand.find_last_not_of(" \t") + 1);
        }

        const auto outputRegister = [&](std::size_t i) -> std::uint8_t {
            return i == 0 ? RAX : RDX;
        };
        const auto operandRegister = [&](int placeholderIndex) -> std::uint8_t {
            if (placeholderIndex >= 0 &&
                static_cast<std::size_t>(placeholderIndex) < outputs.size()) {
                return outputRegister(static_cast<std::size_t>(placeholderIndex));
            }
            const std::size_t inputIndex =
                static_cast<std::size_t>(placeholderIndex >= 0
                    ? placeholderIndex - static_cast<int>(outputs.size())
                    : 0);
            if (inputIndex >= inputs.size()) {
                throw std::runtime_error(
                    "native backend: inline assembly operand placeholder is out of range");
            }
            return inlineAsmRegisterForIndex(inputIndex);
        };

        if (instructionName == "nop") {
            emit8(0x90);
        } else if (instructionName == "mov" && operandStrings.size() == 2) {
            const int destination = placeholder(operandStrings[0]);
            const int source = placeholder(operandStrings[1]);
            if (destination < 0 || source < 0) {
                throw std::runtime_error(
                    "native backend: mov requires %N operand placeholders");
            }
            movReg(operandRegister(destination), operandRegister(source));
        } else if (instructionName == "lea" && operandStrings.size() == 2) {
            const int destination = placeholder(operandStrings[0]);
            const int source = placeholder(operandStrings[1]);
            if (destination < 0 || source < 0) {
                throw std::runtime_error(
                    "native backend: lea requires %N operand placeholders");
            }
            movReg(operandRegister(destination), operandRegister(source));
        } else if ((instructionName == "add" ||
                    instructionName == "sub" ||
                    instructionName == "and" ||
                    instructionName == "or" ||
                    instructionName == "xor" ||
                    instructionName == "cmp" ||
                    instructionName == "test") &&
                   operandStrings.size() == 2) {
            const int destination = placeholder(operandStrings[0]);
            const int source = placeholder(operandStrings[1]);
            if (destination < 0 || source < 0) {
                throw std::runtime_error(
                    "native backend: " + instructionName +
                    " requires %N operand placeholders");
            }
            const std::uint8_t destinationReg = operandRegister(destination);
            const std::uint8_t sourceReg = operandRegister(source);
            if (instructionName == "add") {
                movReg(R12, sourceReg);
                movReg(RAX, destinationReg);
                rex(true, RAX, R12);
                emit8(0x03);
                modrm(3, RAX, R12);
                if (destinationReg == RDX) movReg(RDX, RAX);
            } else if (instructionName == "sub") {
                movReg(R12, sourceReg);
                movReg(RAX, destinationReg);
                rex(true, RAX, R12);
                emit8(0x2B);
                modrm(3, RAX, R12);
                if (destinationReg == RDX) movReg(RDX, RAX);
            } else if (instructionName == "and") {
                movReg(R12, sourceReg);
                movReg(RAX, destinationReg);
                rex(true, RAX, R12);
                emit8(0x23);
                modrm(3, RAX, R12);
                if (destinationReg == RDX) movReg(RDX, RAX);
            } else if (instructionName == "or") {
                movReg(R12, sourceReg);
                movReg(RAX, destinationReg);
                rex(true, RAX, R12);
                emit8(0x0B);
                modrm(3, RAX, R12);
                if (destinationReg == RDX) movReg(RDX, RAX);
            } else if (instructionName == "xor") {
                movReg(R12, sourceReg);
                movReg(RAX, destinationReg);
                rex(true, RAX, R12);
                emit8(0x33);
                modrm(3, RAX, R12);
                if (destinationReg == RDX) movReg(RDX, RAX);
            }
            if (instructionName == "cmp") cmp(destinationReg, sourceReg);
            if (instructionName == "test") binary(0x85, destinationReg, sourceReg);
        } else if (instructionName == "inc" || instructionName == "dec" ||
                   instructionName == "neg" || instructionName == "not") {
            if (operandStrings.size() != 1) {
                throw std::runtime_error(
                    "native backend: " + instructionName +
                    " requires one operand");
            }
            const int destination = placeholder(operandStrings[0]);
            if (destination < 0) {
                throw std::runtime_error(
                    "native backend: " + instructionName +
                    " requires a %N operand placeholder");
            }
            const std::uint8_t reg = operandRegister(destination);
            if (instructionName == "inc") {
                rex(true, 0, reg);
                emit8(0xFF);
                modrm(3, 0, reg);
            } else if (instructionName == "dec") {
                rex(true, 0, reg);
                emit8(0xFF);
                modrm(3, 1, reg);
            } else if (instructionName == "neg") {
                rex(true, 0, reg);
                emit8(0xF7);
                modrm(3, 3, reg);
            } else {
                rex(true, 0, reg);
                emit8(0xF7);
                modrm(3, 2, reg);
            }
        } else if (instructionName == "imul" && operandStrings.size() == 2) {
            const int destination = placeholder(operandStrings[0]);
            const int source = placeholder(operandStrings[1]);
            if (destination < 0 || source < 0) {
                throw std::runtime_error(
                    "native backend: imul requires %N operand placeholders");
            }
            imul(operandRegister(destination), operandRegister(source));
        } else {
            throw std::runtime_error(
                "native backend: unsupported inline assembly instruction '" +
                instructionName + "'");
        }

        for (std::size_t i = 0; i < outputs.size(); ++i) {
            std::uint8_t resultRegister = i == 0 ? RAX : RDX;
            loadValue(*outputs[i], R11);
            rex(true, resultRegister, R11);
            emit8(0x89);
            modrm(0, resultRegister, R11);
        }

        popInlineAsmRegister(R12);
        popInlineAsmRegister(R11);
        for (auto clobber = clobbers.rbegin();
             clobber != clobbers.rend(); ++clobber) {
            popInlineAsmRegister(*clobber);
        }
        (void)memoryClobber;
    }

    void emitNativeCallResult(
        const Instruction& instruction,
        const Function& target
    ) {
        if (isNativeAggregateType(target.returnType)) {
            if (instruction.result.empty()) return;
            const auto storage = aggregateStorage_.find(instruction.result);
            if (storage == aggregateStorage_.end()) {
                throw std::runtime_error(
                    "native backend: aggregate call result has no local storage");
            }
            if (aggregateReturnUsesHiddenPointer(target.returnType)) return;
            movLoad(R10, storage->second.addressSlot);
            const std::size_t size = storage->second.size;
            if (windowsAbi_) {
                if (size == 1 || size == 2 || size == 4 || size == 8) {
                    storeRawMemory(R10, 0, RAX, size);
                } else {
                    storeAggregateRegister(R10, 0, RAX, size);
                }
                return;
            }
            const auto classification =
                classifySystemVAggregate(target.returnType);
            std::uint8_t integerIndex = 0;
            std::uint8_t floatIndex = 0;
            std::uint8_t integerRegistersUsed[2]{RAX, RDX};
            for (std::size_t index = 0;
                 index < classification.eightbytes.size(); ++index) {
                const std::size_t byteOffset = index * 8;
                const std::size_t byteSize = std::min<std::size_t>(
                    8, size - byteOffset);
                if (classification.eightbytes[index] ==
                    SystemVEightbyteClass::Sse) {
                    gprMoveFromXmm(RAX, floatIndex++);
                } else {
                    movReg(RAX, integerRegistersUsed[integerIndex++]);
                }
                storeRawMemory(R10, static_cast<std::int32_t>(byteOffset),
                               RAX, byteSize);
            }
            return;
        }
        if (isType(target.returnType, TypeKind::Number)) {
            storeNumericCallResult(instruction);
        } else {
            storeResult(instruction);
        }
    }

    void emitCallInstruction(
        const Instruction& instruction,
        const std::string& functionName
    ) {
        requireOperands(instruction, 1);
        if (instruction.opcode() == Opcode::Call &&
            instruction.operands[0].name == "__zp_asm") {
            emitInlineAsm(instruction);
            return;
        }
        if (instruction.opcode() == Opcode::Call &&
            instruction.operands[0].name.starts_with("__zplus_binding$")) {
            const Type& targetType = instruction.operands[0].type;
            if (targetType.kind != TypeKind::Function) {
                throw std::runtime_error(
                    "native backend: indirect call target is not a function pointer");
            }
            if (targetType.isClosureFunction) {
                if (!windowsAbi_) {
                    throw std::runtime_error(
                        "native backend: closure function values are not implemented");
                }
                emitWindowsFunctionValueCall(instruction, functionName);
                return;
            }
            loadValue(instruction.operands[0], RAX);
            testRax();
            movReg(R12, RAX);
            const std::string nullLabel =
                "__null_function_pointer_" + std::to_string(uniqueLabel_++);
            const std::string doneLabel =
                "__function_pointer_done_" + std::to_string(uniqueLabel_++);
            emitJump(0x84, nullLabel);
            Function target;
            target.name = "__function_pointer";
            target.returnType = targetType.returnType
                ? *targetType.returnType
                : Type::voidType();
            for (std::size_t index = 0;
                 index < targetType.parameters.size(); ++index) {
                target.parameters.emplace_back(
                    "__arg" + std::to_string(index),
                    targetType.parameters[index]);
            }
            emitNativeFunctionArguments(instruction, target);
            emit8(0x41); emit8(0xFF); emit8(0xD4);
            emitNativeCallResult(instruction, target);
            emitJump(0xFF, doneLabel);
            localLabels_[nullLabel] = code_.size();
            if (freestanding_) {
                emit8(0x0F);
                emit8(0x0B);
            } else {
                movImm(windowsAbi_ ? RCX : RDI, 0);
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::InvalidFunctionCall, windowsAbi_),
                    windowsAbi_ ? "zgraphics_runtime.dll"
                                : "libzplus_input_runtime.so");
                emitExceptionDispatch(functionName);
                movImm(RAX, 0);
                storeResult(instruction);
            }
            localLabels_[doneLabel] = code_.size();
            return;
        }
        if (instruction.opcode() == Opcode::CallIndirect) {
            const Type& targetType = instruction.operands[0].type;
            if (targetType.kind != TypeKind::Function) {
                throw std::runtime_error(
                    "native backend: indirect call target is not a function pointer");
            }
            loadValue(instruction.operands[0], RAX);
            testRax();
            movReg(R12, RAX);
            const std::string nullLabel =
                "__null_function_pointer_" + std::to_string(uniqueLabel_++);
            const std::string doneLabel =
                "__function_pointer_done_" + std::to_string(uniqueLabel_++);
            emitJump(0x84, nullLabel);

            Function target;
            target.name = "__function_pointer";
            target.returnType = targetType.returnType
                ? *targetType.returnType
                : Type::voidType();
            for (std::size_t index = 0;
                 index < targetType.parameters.size(); ++index) {
                target.parameters.emplace_back(
                    "__arg" + std::to_string(index),
                    targetType.parameters[index]);
            }
            emitNativeFunctionArguments(instruction, target);
            emit8(0x41);
            emit8(0xFF);
            emit8(0xD4);
            emitNativeCallResult(instruction, target);
            emitJump(0xFF, doneLabel);

            localLabels_[nullLabel] = code_.size();
            if (freestanding_) {
                emit8(0x0F);
                emit8(0x0B);
            } else {
                movImm(windowsAbi_ ? RCX : RDI, 0);
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::InvalidFunctionCall, windowsAbi_),
                    windowsAbi_ ? "zgraphics_runtime.dll"
                                : "libzplus_input_runtime.so");
                emitExceptionDispatch(functionName);
                movImm(RAX, 0);
                storeResult(instruction);
            }
            if (windowsAbi_) {
                emitWindowsFunctionValueCall(instruction, functionName);
                emitJump(0xFF, doneLabel);
            }
            localLabels_[doneLabel] = code_.size();
            return;
        }
        const std::string& callee = instruction.operands[0].name;
        if (emitFreestandingIntrinsic(instruction, callee)) {
            return;
        }
        if (callee == "__zp_raw_alloc" || callee == "__zp_raw_free" ||
            callee == "__zp_raw_realloc" ||
            callee == "__zp_raw_aligned_alloc") {
            const std::size_t count = instruction.operands.size() - 1;
            const std::size_t expected =
                callee == "__zp_raw_alloc" || callee == "__zp_raw_free" ? 1 : 2;
            if (count != expected) {
                throw std::runtime_error(
                    "native backend: invalid argument count for " + callee);
            }
            const std::uint8_t firstArgument = windowsAbi_ ? RCX : RDI;
            const std::uint8_t secondArgument = windowsAbi_ ? RDX : RSI;
            loadValue(instruction.operands[1], firstArgument);
            if (count == 2) loadValue(instruction.operands[2], secondArgument);
            RuntimeAbiKind kind = RuntimeAbiKind::RawAllocate;
            if (callee == "__zp_raw_free") kind = RuntimeAbiKind::RawFree;
            else if (callee == "__zp_raw_realloc") kind = RuntimeAbiKind::RawReallocate;
            else if (callee == "__zp_raw_aligned_alloc") {
                kind = RuntimeAbiKind::RawAlignedAllocate;
            }
            emitImportCall(runtimeSymbol(kind, windowsAbi_), windowsAbi_
                ? "zgraphics_runtime.dll" : "libzplus_input_runtime.so");
            if (windowsAbi_) usesZGraphicsRuntime_ = true;
            else usesInputRuntime_ = true;
            if (callee != "__zp_raw_free") storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (callee == "string" && !module_.findFunction(callee)) {
            if (instruction.operands.size() != 2 ||
                !isStringValue(instruction.operands[1])) {
                throw std::runtime_error(
                    "native backend: string expects exactly one string argument");
            }
            loadValue(instruction.operands[1], RAX);
            storeResult(instruction);
            return;
        }
        if (callee == "say" || callee == "printz" || callee == "printm") {
            emitWriteCall(instruction, functionName);
            return;
        }
        const bool graphicsBuiltin = callee.rfind("__zgraphics_", 0) == 0;
        const bool audioBuiltin = callee.rfind("__zaudio_", 0) == 0;
        const bool physicsBuiltin = callee.rfind("__zphysics_", 0) == 0;
        const bool stringBuiltin = callee == "__zplus_stringConcat";
        const bool inputBuiltin =
            callee == "read" || callee == "read_number" ||
            callee == "read_integer" || callee == "read_boolean";
        const bool stringRead = callee == "read" &&
            instruction.resultType.kind ==
                zplus::semantic::TypeKind::String;
        if (inputBuiltin) {
            if (instruction.operands.size() > 2) {
                throw std::runtime_error(
                    "native backend: " + callee +
                    " expects at most one prompt argument");
            }
            std::string symbol;
            if (callee == "read") {
                switch (instruction.resultType.kind) {
                    case zplus::semantic::TypeKind::String:
                        symbol = windowsAbi_
                            ? "zpi_read_transient"
                            : "zpi_read_managed";
                        break;
                    case zplus::semantic::TypeKind::Int:
                        symbol = "zpi_read_int";
                        break;
                    case zplus::semantic::TypeKind::Number:
                        symbol = "zpi_read_typed_number";
                        break;
                    case zplus::semantic::TypeKind::Boolean:
                        symbol = "zpi_read_typed_boolean";
                        break;
                    default:
                        throw std::runtime_error(
                            "native backend: read<T> has an unsupported result type");
                }
            } else if (callee == "read_number") {
                symbol = "zpi_read_number";
            } else if (callee == "read_integer") {
                symbol = "zpi_read_integer";
            } else {
                symbol = "zpi_read_boolean";
            }
            const std::uint8_t contextArgument = windowsAbi_ ? RCX : RDI;
            leaRip(contextArgument, addString(
                nativeRuntimeContext(instruction.location, functionName,
                                     module_)));
            emitImportCall("zpi_set_runtime_context",
                windowsAbi_ ? "zplus_input_runtime.dll"
                            : "libzplus_input_runtime.so");
            if (instruction.operands.size() == 2) {
                if (!isStringValue(instruction.operands[1])) {
                    throw std::runtime_error(
                        "native backend: " + callee + " prompt must be a string");
                }
                const std::uint8_t argument = windowsAbi_ ? RCX : RDI;
                loadValue(instruction.operands[1], argument);
                if (usesManagedMemory_) {
                    emitNativeStringDataCall();
                    movReg(argument, RAX);
                }
            }
            if (instruction.operands.size() == 2) {
                symbol += "_prompt";
            }
            emitImportCall(symbol, windowsAbi_
                ? "zplus_input_runtime.dll"
                : "libzplus_input_runtime.so");
            if (stringRead && windowsAbi_) {
                const std::string copyLabel =
                    "__read_copy_managed_" + std::to_string(uniqueLabel_++);
                const std::string doneLabel =
                    "__read_copy_done_" + std::to_string(uniqueLabel_++);
                loadGlobal(kPendingExceptionGlobal, R10);
                testRegister(R10);
                emitJump(0x84, copyLabel);
                storeResult(instruction);
                emitJump(0xFF, doneLabel);
                localLabels_[copyLabel] = code_.size();
                movReg(RCX, RAX);
                emitImportCall("zpg_stringCopy", "zgraphics_runtime.dll");
                storeResult(instruction);
                usesManagedMemory_ = true;
                usesZGraphicsRuntime_ = true;
                localLabels_[doneLabel] = code_.size();
            } else {
                storeResult(instruction);
            }
            return;
        }
        if (callee == "to_string" && !module_.findFunction(callee)) {
            if (!windowsAbi_) {
                throw std::runtime_error(
                    "native backend: to_string requires the Windows x64 managed string runtime");
            }
            if (instruction.operands.size() != 2) {
                throw std::runtime_error(
                    "native backend: to_string expects exactly one numeric argument");
            }
            loadValue(instruction.operands[1], RCX);
            emitImportCall("zpg_numberText", "zgraphics_runtime.dll");
            usesManagedMemory_ = true;
            usesZGraphicsRuntime_ = true;
            storeResult(instruction);
            return;
        }
        static const std::unordered_map<std::string, RuntimeAbiKind> arraySymbols{
            {"push", RuntimeAbiKind::ManagedArrayPush},
            {"pop", RuntimeAbiKind::ManagedArrayPop},
            {"clear", RuntimeAbiKind::ManagedArrayClear},
            {"insert", RuntimeAbiKind::ManagedArrayInsert},
            {"remove", RuntimeAbiKind::ManagedArrayRemove},
            {"contains", RuntimeAbiKind::ManagedArrayContains},
        };
        if (const auto arrayBuiltin = arraySymbols.find(callee);
            arrayBuiltin != arraySymbols.end() && !module_.findFunction(callee)) {
            const std::size_t expected =
                callee == "push" || callee == "contains" || callee == "remove" ? 2 :
                callee == "insert" ? 3 : 1;
            if (instruction.operands.size() != expected + 1) {
                throw std::runtime_error(
                    "native backend: " + callee + " expects " +
                    std::to_string(expected) + " argument(s)");
            }
            const std::uint8_t firstArgument = windowsAbi_ ? RCX : RDI;
            const std::uint8_t secondArgument = windowsAbi_ ? RDX : RSI;
            const std::uint8_t thirdArgument = windowsAbi_ ? R8 : RDX;
            if (callee == "insert") {
                loadValue(instruction.operands[1], firstArgument);
                loadValue(instruction.operands[2], secondArgument);
                loadValue(instruction.operands[3], thirdArgument);
            } else if (callee == "remove") {
                loadValue(instruction.operands[1], firstArgument);
                loadValue(instruction.operands[2], secondArgument);
            } else if (callee == "push" || callee == "contains") {
                loadValue(instruction.operands[1], firstArgument);
                loadValue(instruction.operands[2], secondArgument);
            } else {
                loadValue(instruction.operands[1], firstArgument);
            }
            if (windowsAbi_ &&
                (callee == "push" || callee == "insert")) {
                movImm(
                    callee == "insert" ? R9 : R8,
                    managedReferenceKindForValue(
                        instruction.operands.back()));
            }
            emitImportCall(
                runtimeSymbol(arrayBuiltin->second, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (!windowsAbi_) usesInputRuntime_ = true;
            storeResult(instruction);
            return;
        }
        if (callee.rfind("__zmemory_", 0) == 0) {
            static const std::unordered_map<std::string, std::string> suffixes{
                {"__zmemory_heapUsed", "heapUsed"},
                {"__zmemory_heapObjects", "heapObjects"},
                {"__zmemory_collect", "collect"},
                {"__zmemory_collectionCount", "collectionCount"},
                {"__zmemory_setThreshold", "setThreshold"},
            };
            const auto suffix = suffixes.find(callee);
            if (suffix == suffixes.end()) {
                throw std::runtime_error(
                    "native backend: unsupported managed-memory API '" + callee + "'");
            }
            emitNativeCallArguments(instruction);
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::Memory, windowsAbi_) + suffix->second,
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            return;
        }
        if (audioBuiltin) {
            emitNativeCallArguments(instruction);
            emitImportCall(
                "zpaudio_" + callee.substr(std::string("__zaudio_").size()),
                windowsAbi_ ? "zaudio_runtime.dll" : "libzaudio_runtime.so");
            storeResult(instruction);
            return;
        }
        if (physicsBuiltin) {
            emitNativeCallArguments(instruction);
            emitImportCall(
                "zpphysics_" + callee.substr(std::string("__zphysics_").size()),
                windowsAbi_ ? "zphysics_runtime.dll" : "libzphysics_runtime.so");
            storeResult(instruction);
            return;
        }
        if (callee.rfind("__zstdlib_", 0) == 0) {
            if (!windowsAbi_ &&
                callee.rfind("__zstdlib_collections_", 0) != 0) {
                throw std::runtime_error(
                    "native standard-library runtime is currently supported only on Windows x64"
                );
            }
            emitNativeCallArguments(instruction);
            const std::string suffix =
                callee.substr(std::string("__zstdlib_").size());
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::Collections, windowsAbi_) + suffix,
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (callee.rfind("__zjson_", 0) == 0) {
            if (callee == "__zjson_arrayGet") {
                requireOperands(instruction, 4);
                loadValue(instruction.operands[1], windowsAbi_ ? RCX : RDI);
                loadValue(instruction.operands[2], windowsAbi_ ? RDX : RSI);
                loadValue(instruction.operands[3], windowsAbi_ ? R8 : RDX);
            } else {
                emitNativeCallArguments(instruction);
            }
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::Json, windowsAbi_) +
                    callee.substr(std::string("__zjson_").size()),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (callee.rfind("__zdata_", 0) == 0) {
            if (!windowsAbi_) {
                throw std::runtime_error(
                    "native data-format runtime is currently supported only on Windows x64");
            }
            emitNativeCallArguments(instruction);
            emitImportCall("zpg_data_" + callee.substr(std::string("__zdata_").size()), "zgraphics_runtime.dll");
            usesManagedMemory_ = true;
            usesZGraphicsRuntime_ = true;
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (callee.rfind("__zhttp_", 0) == 0) {
            if (!windowsAbi_) {
                throw std::runtime_error(
                    "native HTTP server runtime is currently supported only on Windows x64"
                );
            }
            emitNativeCallArguments(instruction);
            emitImportCall(
                "zpg_http_" + callee.substr(std::string("__zhttp_").size()),
                "zgraphics_runtime.dll");
            usesManagedMemory_ = true;
            usesZGraphicsRuntime_ = true;
            storeResult(instruction);
            return;
        }
        if (callee.rfind("__zweb_", 0) == 0) {
            if (!windowsAbi_) {
                throw std::runtime_error(
                    "native ZWeb runtime is currently supported only on Windows x64"
                );
            }
            emitNativeCallArguments(instruction);
            emitImportCall(
                "zpg_web_" + callee.substr(std::string("__zweb_").size()),
                "zgraphics_runtime.dll");
            usesManagedMemory_ = true;
            usesZGraphicsRuntime_ = true;
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (callee.rfind("__zsqlite_", 0) == 0) {
            emitNativeCallArguments(instruction);
            emitImportCall(
                std::string(windowsAbi_ ? "zpg_sqlite_" : "zpi_sqlite_") +
                    callee.substr(std::string("__zsqlite_").size()),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            return;
        }
        if (graphicsBuiltin || stringBuiltin) {
            if (!windowsAbi_ && graphicsBuiltin) {
                throw std::runtime_error(
                    "native backend: ZGraphics is supported only by the Windows x64 runtime"
                );
            }
            const std::string symbol = graphicsBuiltin
                ? "zpg_" + callee.substr(std::string("__zgraphics_").size())
                : "zpg_concat";
            emitNativeCallArguments(instruction);
            emitImportCall(
                windowsAbi_ ? symbol :
                    runtimeSymbol(RuntimeAbiKind::ManagedString, false),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            if (stringBuiltin || callee == "__zgraphics_numberText" ||
                callee == "__zgraphics_eventText") {
                usesManagedMemory_ = true;
            }
            storeResult(instruction);
            return;
        }
        if (callee == "length" && !module_.findFunction(callee)) {
            if (instruction.operands.size() != 2) {
                throw std::runtime_error(
                    "native backend: length expects exactly one array argument");
            }
            loadValue(instruction.operands[1], windowsAbi_ ? RCX : RDI);
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedArrayLength, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (!windowsAbi_) usesInputRuntime_ = true;
            storeResult(instruction);
            return;
        }
        const Function* target = module_.findFunction(callee);
        if (!target) {
            if (std::any_of(
                    module_.functions.begin(), module_.functions.end(),
                    [](const Function& candidate) {
                        return candidate.name.starts_with("__zp_lambda_");
                    })) {
                emitWindowsFunctionValueCall(instruction, functionName);
                return;
            }
            loadValue(instruction.operands[0], RAX);
            const std::size_t sourceArgumentCount =
                instruction.operands.size() > 0
                    ? instruction.operands.size() - 1
                    : 0;
            std::vector<const Function*> candidates;
            for (const Function& candidate : module_.functions) {
                if (candidate.isBuiltin ||
                    candidate.external ||
                    candidate.parameters.size() != sourceArgumentCount) {
                    continue;
                }
                candidates.push_back(&candidate);
            }
            if (candidates.empty()) {
                if (allowExternalFunctions_) {
                    emitNativeCallArguments(instruction);
                    emitCall(callee);
                    if (instruction.resultType.kind ==
                        TypeKind::Number) {
                        storeNumericCallResult(instruction);
                    } else {
                        storeResult(instruction);
                    }
                    return;
                }
                throw std::runtime_error(
                    "native backend: no matching function target for '" + callee + "'");
            }

            const std::string doneLabel =
                "__function_value_done_" + std::to_string(uniqueLabel_++);
            for (const Function* candidate : candidates) {
                std::size_t candidateIndex = 0;
                for (; candidateIndex < module_.functions.size(); ++candidateIndex) {
                    if (&module_.functions[candidateIndex] == candidate) break;
                }
                const std::string callLabel =
                    "__function_value_call_" + std::to_string(uniqueLabel_++);
                movImm(R10, static_cast<std::int64_t>(candidateIndex));
                cmp(RAX, R10);
                emitJump(0x84, callLabel);
                localLabels_[callLabel] = code_.size();
                emitNativeFunctionArguments(instruction, *candidate);
                emitCall(!candidate->externalName.empty()
                             ? candidate->externalName
                             : candidate->name);
                emitNativeCallResult(instruction, *candidate);
                emitJump(0xFF, doneLabel);
            }
            movImm(RAX, 0);
            storeResult(instruction);
            localLabels_[doneLabel] = code_.size();
            return;
        }
        emitNativeFunctionArguments(instruction, *target);
        if (target->external ||
            !target->externalName.empty()) {
            emitCall(target->externalName.empty()
                         ? target->name
                         : target->externalName);
        } else {
            emitCall(target->name);
        }
        emitNativeCallResult(instruction, *target);
    }

    void emitNativeFunctionArguments(
        const Instruction& instruction,
        const Function& target
    ) {
        const std::size_t count = instruction.operands.size() - 1;
        if (count != target.parameters.size()) {
            throw std::runtime_error("native backend: argument count mismatch for '" +
                                     target.name + "'");
        }
        std::vector<Type> parameterTypes;
        parameterTypes.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            parameterTypes.push_back(target.parameters[index].type);
        }
        const bool hiddenReturn =
            aggregateReturnUsesHiddenPointer(target.returnType);
        const bool aggregateReturn = isNativeAggregateType(target.returnType);
        const Value returnStorage = aggregateReturn
            ? Value{instruction.result, Value::Kind::Identifier}
            : Value{};

        if (windowsAbi_) {
            if (count > 32) {
                throw std::runtime_error(
                    "native backend: calls may have at most 32 arguments");
            }
            std::size_t position = hiddenReturn ? 1 : 0;
            if (hiddenReturn) {
                if (instruction.result.empty() ||
                    !aggregateStorage_.contains(instruction.result)) {
                    throw std::runtime_error(
                        "native backend: aggregate return has no caller storage");
                }
                loadValue(returnStorage, RCX);
            }
            const auto registers = argumentRegisters();
            const zplus::ir::MemoryLayoutCalculator layout(module_);
            for (std::size_t index = 0; index < count; ++index, ++position) {
                const Value& value = instruction.operands[index + 1];
                const Type& type = target.parameters[index].type;
                const bool aggregate = isNativeAggregateType(type);
                const std::size_t size = aggregate ? layout.sizeOf(type) : 8;
                const bool indirect =
                    aggregate && windowsAggregateIndirect(type);
                if (position < 4) {
                    if (!aggregate && isType(type, TypeKind::Number)) {
                        loadXmmValue(value, static_cast<std::uint8_t>(position));
                    } else if (aggregate && !indirect) {
                        loadAggregateRegister(value, size, RAX);
                        movReg(registers[position], RAX);
                    } else {
                        loadValue(value, RAX);
                        movReg(registers[position], RAX);
                    }
                } else {
                    const std::size_t displacement = 32 +
                        (position - 4) * sizeof(std::uint64_t);
                    if (displacement > static_cast<std::size_t>(
                            std::numeric_limits<std::int32_t>::max())) {
                        throw std::runtime_error(
                            "native backend: Windows outgoing argument area is too large");
                    }
                    if (aggregate && !indirect) {
                        loadAggregateRegister(value, size, RAX);
                        storeAggregateRegister(
                            RSP, static_cast<std::int32_t>(displacement),
                            RAX, size);
                    } else {
                        loadValue(value, RAX);
                        movStoreRspDisp(static_cast<std::int32_t>(displacement),
                                        RAX);
                    }
                }
            }
            return;
        }

        const SystemVCallPlan plan =
            systemVCallPlan(parameterTypes, hiddenReturn);
        if (hiddenReturn) {
            if (instruction.result.empty() ||
                !aggregateStorage_.contains(instruction.result)) {
                throw std::runtime_error(
                    "native backend: aggregate return has no caller storage");
            }
            loadValue(returnStorage, RDI);
        }
        const auto integerRegisters = argumentRegisters();
        for (std::size_t index = 0; index < count; ++index) {
            const Value& value = instruction.operands[index + 1];
            const SystemVPlannedArgument& location = plan.arguments[index];
            if (location.aggregate) {
                const std::size_t size =
                    zplus::ir::MemoryLayoutCalculator(module_).sizeOf(
                        target.parameters[index].type);
                if (location.onStack) {
                    loadValue(value, R10);
                    for (std::size_t offset = 0; offset < size;) {
                        const std::size_t width = aggregateChunkWidth(size - offset);
                        loadRawMemory(RAX, R10,
                                      static_cast<std::int32_t>(offset), width);
                        storeRawMemory(RSP,
                            static_cast<std::int32_t>(location.stackOffset + offset),
                            RAX, width);
                        offset += width;
                    }
                } else {
                    for (const SystemVAggregatePiece& piece : location.pieces) {
                        loadAggregateChunk(value, piece.byteOffset,
                                           piece.byteSize, RAX);
                        if (piece.classification ==
                            SystemVEightbyteClass::Sse) {
                            xmmMoveFromGpr(piece.registerIndex, RAX);
                        } else {
                            movReg(integerRegisters[piece.registerIndex], RAX);
                        }
                    }
                }
            } else if (location.onStack) {
                if (location.floatingPoint) {
                    loadXmmValue(value, 15);
                    gprMoveFromXmm(RAX, 15);
                } else {
                    loadValue(value, RAX);
                }
                movStoreRspDisp(static_cast<std::int32_t>(location.stackOffset),
                                RAX);
            } else if (location.floatingPoint) {
                loadXmmValue(value, location.registerIndex);
            } else {
                loadValue(value, integerRegisters[location.registerIndex]);
            }
        }
    }

    void emitFloatingComparison(
        const Instruction& instruction,
        Opcode opcode
    ) {
        const std::uint8_t left =
            loadXmmOperand(instruction.operands[0], 0);
        const std::uint8_t right =
            loadXmmOperand(instruction.operands[1], 1);
        xmmCompare(left, right);
        movImm(RAX, 0);
        movImm(R10, 0);
        if (opcode == Opcode::CmpEq) {
            setConditionTo(0x94, RAX);
            setConditionTo(0x9B, R10);
            binary(0x21, RAX, R10);
        } else if (opcode == Opcode::CmpNe) {
            setConditionTo(0x95, RAX);
            setConditionTo(0x9A, R10);
            binary(0x09, RAX, R10);
        } else if (opcode == Opcode::CmpLt) {
            setConditionTo(0x92, RAX);
            setConditionTo(0x9B, R10);
            binary(0x21, RAX, R10);
        } else if (opcode == Opcode::CmpLe) {
            setConditionTo(0x96, RAX);
            setConditionTo(0x9B, R10);
            binary(0x21, RAX, R10);
        } else if (opcode == Opcode::CmpGt) {
            setConditionTo(0x97, RAX);
        } else if (opcode == Opcode::CmpGe) {
            setConditionTo(0x93, RAX);
        } else {
            throw std::runtime_error(
                "native backend: unsupported floating comparison '" +
                std::string(zplus::ir::opcodeToString(opcode)) + "'");
        }
        storeResult(instruction);
    }

    void emitWindowsFunctionValueCall(
        const Instruction& instruction,
        const std::string& functionName
    ) {
        requireOperands(instruction, 1);
        const std::size_t argumentCount = instruction.operands.size() - 1;
        std::vector<std::pair<const Function*, std::size_t>> candidates;
        for (const Function& candidate : module_.functions) {
            if (candidate.isBuiltin || candidate.external) continue;
            if (candidate.name.starts_with("__zp_lambda_")) {
                if (candidate.requiredParameterCount != argumentCount ||
                    candidate.requiredParameterCount > candidate.parameters.size()) {
                    continue;
                }
                candidates.emplace_back(
                    &candidate,
                    candidate.parameters.size() -
                        candidate.requiredParameterCount);
            } else if (candidate.parameters.size() == argumentCount) {
                candidates.emplace_back(&candidate, 0);
            }
        }
        if (candidates.empty()) {
            throw std::runtime_error(
                "native backend: no function target accepts " +
                std::to_string(argumentCount) + " argument(s)");
        }

        const std::string namedReference =
            "__function_value_named_" + std::to_string(uniqueLabel_++);
        const std::string dispatchDone =
            "__function_value_done_" + std::to_string(uniqueLabel_++);
        const auto runtimeLibrary = windowsAbi_
            ? "zgraphics_runtime.dll" : "libzplus_input_runtime.so";
        loadValue(instruction.operands.front(), RAX);
        movStore(slot(kFunctionValueSlot), RAX);
        movReg(windowsAbi_ ? RCX : RDI, RAX);
        emitImportCall(
            runtimeSymbol(RuntimeAbiKind::ManagedClosureIs, windowsAbi_),
            runtimeLibrary);
        testRax();
        emitJump(0x84, namedReference);
        movLoad(windowsAbi_ ? RCX : RDI, slot(kFunctionValueSlot));
        emitImportCall(
            runtimeSymbol(RuntimeAbiKind::ManagedClosureFunctionIndex, windowsAbi_),
            runtimeLibrary);
        movStore(slot(kFunctionIndexSlot), RAX);
        emitExceptionDispatch(functionName);
        emitJump(0xFF, namedReference + "_dispatch");

        localLabels_[namedReference] = code_.size();
        movLoad(RAX, slot(kFunctionValueSlot));
        movStore(slot(kFunctionIndexSlot), RAX);
        localLabels_[namedReference + "_dispatch"] = code_.size();

        for (const auto& [candidate, captureCount] : candidates) {
            const auto candidatePosition = std::find_if(
                module_.functions.begin(), module_.functions.end(),
                [candidate](const Function& function) {
                    return &function == candidate;
                });
            if (candidatePosition == module_.functions.end()) {
                throw std::runtime_error(
                    "native backend: function-value target is no longer available");
            }
            const std::size_t candidateIndex =
                static_cast<std::size_t>(
                    std::distance(module_.functions.begin(), candidatePosition));
            const std::string nextCandidateLabel =
                "__function_value_next_" + std::to_string(uniqueLabel_++);
            movLoad(RAX, slot(kFunctionIndexSlot));
            movImm(R10, static_cast<std::int64_t>(candidateIndex));
            cmp(RAX, R10);
            emitJump(0x85, nextCandidateLabel);

            Instruction callInstruction = instruction;
            if (captureCount != 0) {
                callInstruction.operands.clear();
                callInstruction.operands.emplace_back(
                    candidate->name, Value::Kind::Identifier);
                for (std::size_t index = 0; index < captureCount; ++index) {
                    movLoad(windowsAbi_ ? RCX : RDI,
                            slot(kFunctionValueSlot));
                    movImm(windowsAbi_ ? RDX : RSI,
                           static_cast<std::int64_t>(index));
                    emitImportCall(
                        runtimeSymbol(RuntimeAbiKind::ManagedClosureCapture,
                                      windowsAbi_),
                        runtimeLibrary);
                    const std::string scratchName =
                        std::string(kClosureCaptureScratchPrefix) +
                        std::to_string(index);
                    movStore(slot(scratchName), RAX);
                    emitExceptionDispatch(functionName);
                    Value captured{scratchName, Value::Kind::Identifier};
                    captured.type = candidate->parameters[index].type;
                    callInstruction.operands.push_back(std::move(captured));
                }
                for (std::size_t index = 0; index < argumentCount; ++index) {
                    callInstruction.operands.push_back(
                        instruction.operands[index + 1]);
                }
            }

            emitNativeFunctionArguments(callInstruction, *candidate);
            emitCall(!candidate->externalName.empty()
                         ? candidate->externalName
                         : candidate->name);
            emitNativeCallResult(instruction, *candidate);
            for (std::size_t index = 0; index < captureCount; ++index) {
                movStoreZero(slot(
                    std::string(kClosureCaptureScratchPrefix) +
                    std::to_string(index)));
            }
            movStoreZero(slot(kFunctionValueSlot));
            movStoreZero(slot(kFunctionIndexSlot));
            emitJump(0xFF, dispatchDone);
            localLabels_[nextCandidateLabel] = code_.size();
        }

        movLoad(windowsAbi_ ? RCX : RDI, slot(kFunctionValueSlot));
        emitImportCall(
            runtimeSymbol(RuntimeAbiKind::InvalidFunctionCall, windowsAbi_),
            runtimeLibrary);
        emitExceptionDispatch(functionName);
        movImm(RAX, 0);
        storeResult(instruction);
        emitJump(0xFF, dispatchDone);
        localLabels_[dispatchDone] = code_.size();
    }

    void emitNativeCallArguments(const Instruction& instruction) {
        const std::size_t count = instruction.operands.size() - 1;
        const auto registers = argumentRegisters();
        if (windowsAbi_ && count > 32) {
            const std::string& callee = instruction.operands[0].name;
            throw std::runtime_error("native backend: too many arguments for native call '" +
                                     callee + "'");
        }
        if (windowsAbi_) {
            for (std::size_t i = registers.size(); i < count; ++i) {
                loadValue(instruction.operands[i + 1], RAX);
                movStoreRspDisp(32 + static_cast<std::int32_t>(
                    (i - registers.size()) * sizeof(std::uint64_t)), RAX);
            }
            for (std::size_t i = 0; i < std::min(count, registers.size()); ++i) {
                loadValue(instruction.operands[i + 1], registers[i]);
            }
        } else {
            for (std::size_t i = 0; i < count; ++i) {
                const Value& value = instruction.operands[i + 1];
                if (i >= registers.size()) {
                    const std::size_t displacement =
                        (i - registers.size()) * sizeof(std::uint64_t);
                    if (displacement > static_cast<std::size_t>(
                            std::numeric_limits<std::int32_t>::max())) {
                        throw std::runtime_error(
                            "native backend: System V outgoing argument area is too large");
                    }
                    loadValue(value, RAX);
                    movStoreRspDisp(static_cast<std::int32_t>(displacement), RAX);
                } else {
                    loadValue(value, registers[i]);
                }
            }
        }
    }

    void movStoreRspDisp(std::int32_t displacement, std::uint8_t source) {
        rex(true, source, RSP);
        emit8(0x89);
        modrm(2, source, RSP);
        emit8(0x24);
        emit32(displacement);
    }

    void movLoadRspDisp(std::uint8_t destination, std::int32_t displacement) {
        rex(true, destination, RSP);
        emit8(0x8B);
        modrm(2, destination, RSP);
        emit8(0x24);
        emit32(displacement);
    }

    std::uint8_t comparisonCondition(
        Opcode opcode,
        bool unsignedComparison = false
    ) const {
        if (opcode == Opcode::CmpEq) return 0x94;
        if (opcode == Opcode::CmpNe) return 0x95;
        if (unsignedComparison) {
            if (opcode == Opcode::CmpLt) return 0x92;
            if (opcode == Opcode::CmpLe) return 0x96;
            if (opcode == Opcode::CmpGt) return 0x97;
            if (opcode == Opcode::CmpGe) return 0x93;
        }
        if (opcode == Opcode::CmpLt) return 0x9C;
        if (opcode == Opcode::CmpLe) return 0x9E;
        if (opcode == Opcode::CmpGt) return 0x9F;
        if (opcode == Opcode::CmpGe) return 0x9D;
        throw std::runtime_error(
            "native backend: unsupported comparison opcode '" +
            std::string(zplus::ir::opcodeToString(opcode)) + "'");
    }

    void clearPendingException() {
        movImm(RAX, 0);
        storeGlobal(kPendingExceptionGlobal, RAX);
    }

    std::vector<std::string> deferSitesForUnwind(std::size_t scopeDepth) const {
        std::vector<std::string> result;
        for (auto site = deferredSites_.rbegin(); site != deferredSites_.rend(); ++site) {
            if (site->scopeDepth >= scopeDepth) {
                result.push_back(site->id);
            }
        }
        return result;
    }

    void emitDeferredCleanup(
        const std::vector<std::string>& siteIds,
        const std::string& functionName
    ) {
        loadGlobal(kPendingExceptionGlobal, RAX);
        movStore(slot(kCleanupOriginalSlot), RAX);
        movStoreZero(slot(kCleanupFirstSlot));
        clearPendingException();

        for (const std::string& siteId : siteIds) {
            const auto found = deferredSiteIndices_.find(siteId);
            if (found == deferredSiteIndices_.end()) {
                throw std::runtime_error(
                    "native backend: unknown deferred call site '" + siteId + "'");
            }
            const DeferredSite& site = deferredSites_[found->second];
            const std::string skipLabel =
                "__zp_defer_skip_" + std::to_string(uniqueLabel_++);

            movLoad(RAX, slot(site.flagSlot));
            testRax();
            emitJump(0x84, skipLabel);
            movStoreZero(slot(site.flagSlot));

            Instruction deferredCall{Opcode::Call};
            deferredCall.operands.emplace_back(
                site.callee, Value::Kind::Identifier);
            for (const std::string& argumentSlot : site.argumentSlots) {
                deferredCall.operands.emplace_back(
                    argumentSlot, Value::Kind::Identifier);
            }
            emitCallInstruction(deferredCall, functionName);

            loadGlobal(kPendingExceptionGlobal, RAX);
            testRax();
            emitJump(0x84, skipLabel);
            movLoad(R10, slot(kCleanupFirstSlot));
            testRegister(R10);
            const std::string alreadyCaptured =
                "__zp_defer_error_saved_" + std::to_string(uniqueLabel_++);
            emitJump(0x85, alreadyCaptured);
            loadGlobal(kPendingExceptionGlobal, RAX);
            movStore(slot(kCleanupFirstSlot), RAX);
            localLabels_[alreadyCaptured] = code_.size();
            clearPendingException();
            localLabels_[skipLabel] = code_.size();
            for (const std::string& argumentSlot : site.argumentSlots) {
                movStoreZero(slot(argumentSlot));
            }
        }

        const std::string useCleanupError =
            "__zp_defer_use_error_" + std::to_string(uniqueLabel_++);
        const std::string cleanupDone =
            "__zp_defer_cleanup_done_" + std::to_string(uniqueLabel_++);
        movLoad(RAX, slot(kCleanupFirstSlot));
        testRax();
        emitJump(0x85, useCleanupError);
        movLoad(RAX, slot(kCleanupOriginalSlot));
        storeGlobal(kPendingExceptionGlobal, RAX);
        emitJump(0xFF, cleanupDone);
        localLabels_[useCleanupError] = code_.size();
        movLoad(RAX, slot(kCleanupFirstSlot));
        storeGlobal(kPendingExceptionGlobal, RAX);
        localLabels_[cleanupDone] = code_.size();
        movStoreZero(slot(kCleanupOriginalSlot));
        movStoreZero(slot(kCleanupFirstSlot));
    }

    void emitExceptionReturn(const std::string& functionName) {
        const Function* function = module_.findFunction(functionName);
        if (function && isType(function->returnType, TypeKind::Number)) {
            movImm(RAX, 0);
            xmmMoveFromGpr(0, RAX);
        } else {
            movImm(RAX, 0);
        }
        if (usesManagedMemory_) {
            emitManagedFrameExit();
        }
        if (function && isType(function->returnType, TypeKind::Number)) {
            movImm(RAX, 0);
            xmmMoveFromGpr(0, RAX);
        } else {
            movImm(RAX, 0);
        }
        emit8(0xC9);
        emit8(0xC3);
    }

    void emitExceptionDispatch(const std::string& functionName) {
        const std::string noException =
            "__zp_no_exception_" + std::to_string(uniqueLabel_++);
        const std::string handlerActive =
            "__zp_handler_active_" + std::to_string(uniqueLabel_++);

        loadGlobal(kPendingExceptionGlobal, RAX);
        testRax();
        emitJump(0x84, noException);

        movLoad(R11, slot(kActiveHandlerSlot));
        testRegister(R11);
        emitJump(0x85, handlerActive);

        emitDeferredCleanup(
            deferSitesForUnwind(0), functionName);
        emitExceptionReturn(functionName);

        localLabels_[handlerActive] = code_.size();
        movLoad(R11, slot(kActiveHandlerSlot));
        jumpRegister(R11);
        localLabels_[noException] = code_.size();
    }

    void emitCatchEntry(
        const HandlerSite& handler,
        const std::string& functionName
    ) {
        movLoad(RAX, slot(handler.previousHandlerSlot));
        movStore(slot(kActiveHandlerSlot), RAX);
        loadGlobal(kPendingExceptionGlobal, RAX);
        movStore(slot(handler.caughtExceptionSlot), RAX);
        clearPendingException();

        emitDeferredCleanup(
            deferSitesForUnwind(handler.scopeDepth), functionName);
        emitExceptionDispatch(functionName);

        movLoad(RAX, slot(handler.caughtExceptionSlot));
        storeVariable(handler.binding, RAX);
        movStoreZero(slot(handler.caughtExceptionSlot));
        errorBindings_.insert(handler.binding);
        valueTypes_[handler.binding] = "string";
        stringSlots_.insert(handler.binding);
    }

    void emitInstruction(const Instruction& instruction, const std::string& functionName) {
        const Opcode op = instruction.opcode();
        if (!zplus::ir::isValidOpcode(op)) {
            const std::string_view invalidName = instruction.opcodeName();
            throw std::runtime_error(
                "native backend: invalid IR opcode '" +
                (invalidName.empty() ? std::string("<invalid>")
                                     : std::string(invalidName)) +
                "'");
        }
        if (op == Opcode::ScopePush) {
            return;
        }
        if (op == Opcode::ScopePop) {
            if (!instruction.scopeId.empty()) {
                const auto found = deferredByScope_.find(instruction.scopeId);
                if (found != deferredByScope_.end()) {
                    std::vector<std::string> siteIds(
                        found->second.rbegin(), found->second.rend());
                    emitDeferredCleanup(siteIds, functionName);
                }
            }
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::TryPush) {
            requireOperands(instruction, 2);
            const auto found =
                handlerSites_.find(instruction.operands[0].name);
            if (found == handlerSites_.end()) {
                throw std::runtime_error(
                    "native backend: missing handler metadata for '" +
                    instruction.operands[0].name + "'");
            }
            movLoad(RAX, slot(kActiveHandlerSlot));
            movStore(slot(found->second.previousHandlerSlot), RAX);
            leaCodeLabel(
                RAX, blockLabel(functionName, instruction.operands[0].name));
            movStore(slot(kActiveHandlerSlot), RAX);
            return;
        }
        if (op == Opcode::TryPop) {
            requireOperands(instruction, 1);
            const auto found =
                handlerSites_.find(instruction.operands[0].name);
            if (found == handlerSites_.end()) {
                throw std::runtime_error(
                    "native backend: missing handler metadata for '" +
                    instruction.operands[0].name + "'");
            }
            movLoad(RAX, slot(found->second.previousHandlerSlot));
            movStore(slot(kActiveHandlerSlot), RAX);
            return;
        }
        if (op == Opcode::Throw) {
            requireOperands(instruction, 1);
            loadValue(instruction.operands[0], RAX);
            storeGlobal(kPendingExceptionGlobal, RAX);
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::ConvertInt) {
            requireOperands(instruction, 1);
            const Value& sourceValue = instruction.operands[0];
            const TypeKind sourceType = isInteger(sourceValue)
                ? integerType(sourceValue)
                : sourceValue.type.kind == TypeKind::Unknown &&
                        inferredType(sourceValue) == "number"
                    ? TypeKind::Number
                    : sourceValue.type.kind;
            const TypeKind targetType = instruction.resultType.kind;
            if (targetType == TypeKind::Number) {
                loadXmmValue(sourceValue, 0);
                storeXmmResult(instruction, 0);
                return;
            }
            if (!zplus::semantic::isIntegerType(targetType)) {
                throw std::runtime_error(
                    "native backend: invalid numeric conversion result type");
            }

            const std::string invalidLabel =
                "__integer_conversion_invalid_" +
                std::to_string(uniqueLabel_++);
            const std::string doneLabel =
                "__integer_conversion_done_" +
                std::to_string(uniqueLabel_++);
            std::string negativeUnsignedLabel;
            std::string nonFiniteLabel;
            if (sourceType == TypeKind::Number) {
                const std::uint8_t source = loadXmmOperand(sourceValue, 0);
                nonFiniteLabel =
                    "__integer_conversion_non_finite_" +
                    std::to_string(uniqueLabel_++);
                const unsigned width =
                    zplus::semantic::integerWidthBits(targetType);
                const bool signedTarget =
                    zplus::semantic::isSignedIntegerType(targetType);
                const double upper =
                    std::ldexp(1.0, signedTarget ? width - 1 : width);
                const double lower =
                    signedTarget && width < 64 ? -upper - 1.0
                                               : signedTarget ? -upper : 0.0;
                const auto compareImmediate =
                    [this, source](double value) {
                        movImm(RAX, std::bit_cast<std::uint64_t>(value));
                        xmmMoveFromGpr(1, RAX);
                        xmmCompare(source, 1);
                    };
                xmmCompare(source, source);
                emitJump(0x8A, nonFiniteLabel);
                compareImmediate(std::numeric_limits<double>::max());
                emitJump(0x87, nonFiniteLabel);
                compareImmediate(-std::numeric_limits<double>::max());
                emitJump(0x82, nonFiniteLabel);
                compareImmediate(upper);
                emitJump(0x8A, invalidLabel);
                emitJump(0x83, invalidLabel);
                compareImmediate(lower);
                if (!signedTarget) {
                    negativeUnsignedLabel =
                        "__integer_conversion_negative_unsigned_" +
                        std::to_string(uniqueLabel_++);
                    emitJump(0x82, negativeUnsignedLabel);
                } else {
                    emitJump(width < 64 ? 0x86 : 0x82, invalidLabel);
                }

                if (targetType == TypeKind::U64) {
                    const std::string lowLabel =
                        "__integer_conversion_u64_low_" +
                        std::to_string(uniqueLabel_++);
                    const std::string convertedLabel =
                        "__integer_conversion_u64_done_" +
                        std::to_string(uniqueLabel_++);
                    compareImmediate(9223372036854775808.0);
                    emitJump(0x82, lowLabel);
                    compareImmediate(9223372036854775808.0);
                    xmmBinary(0x5C, source, 1);
                    convertXmmToSignedInteger(RAX, source);
                    movImm(R10, std::uint64_t{1} << 63);
                    binary(0x01, RAX, R10);
                    emitJump(0xFF, convertedLabel);
                    localLabels_[lowLabel] = code_.size();
                    convertXmmToSignedInteger(RAX, source);
                    localLabels_[convertedLabel] = code_.size();
                } else {
                    convertXmmToSignedInteger(RAX, source);
                }
            } else if (zplus::semantic::isIntegerType(sourceType)) {
                loadValue(sourceValue, RAX);
                const unsigned sourceWidth =
                    zplus::semantic::integerWidthBits(sourceType);
                const unsigned targetWidth =
                    zplus::semantic::integerWidthBits(targetType);
                const bool sourceSigned =
                    zplus::semantic::isSignedIntegerType(sourceType);
                const bool targetSigned =
                    zplus::semantic::isSignedIntegerType(targetType);
                if (targetSigned && sourceSigned &&
                    targetWidth < sourceWidth) {
                    const std::int64_t minimum =
                        -(std::int64_t{1} << (targetWidth - 1));
                    const std::int64_t maximum =
                        (std::int64_t{1} << (targetWidth - 1)) - 1;
                    movImm(R10, static_cast<std::uint64_t>(minimum));
                    cmp(RAX, R10);
                    emitJump(0x8C, invalidLabel);
                    movImm(R10, static_cast<std::uint64_t>(maximum));
                    cmp(RAX, R10);
                    emitJump(0x8F, invalidLabel);
                } else if (!targetSigned && sourceSigned) {
                    negativeUnsignedLabel =
                        "__integer_conversion_negative_unsigned_" +
                        std::to_string(uniqueLabel_++);
                    testRax();
                    emitJump(0x88, negativeUnsignedLabel);
                    if (targetWidth < 64) {
                        movImm(R10, std::uint64_t{1} << targetWidth);
                        cmp(RAX, R10);
                        emitJump(0x83, invalidLabel);
                    }
                } else if (targetSigned && !sourceSigned) {
                    movImm(R10, std::uint64_t{1} << (targetWidth - 1));
                    cmp(RAX, R10);
                    emitJump(0x83, invalidLabel);
                } else if (targetWidth < sourceWidth && targetWidth < 64) {
                    movImm(R10, std::uint64_t{1} << targetWidth);
                    cmp(RAX, R10);
                    emitJump(0x83, invalidLabel);
                }
            } else {
                throw std::runtime_error(
                    "native backend: numeric conversion requires a numeric source");
            }

            emitJump(0xFF, doneLabel);
            if (!nonFiniteLabel.empty()) {
                localLabels_[nonFiniteLabel] = code_.size();
                emitRuntimeFailure(
                    "non-finite number cannot be converted to an integer",
                    instruction.location, functionName);
            }
            if (!negativeUnsignedLabel.empty()) {
                localLabels_[negativeUnsignedLabel] = code_.size();
                emitRuntimeFailure(
                    sourceType == TypeKind::Number
                        ? "negative number cannot be converted to an unsigned integer"
                        : "negative integer cannot be converted to an unsigned type",
                    instruction.location, functionName);
            }
            localLabels_[invalidLabel] = code_.size();
            emitRuntimeFailure(
                "numeric conversion is outside the destination range",
                instruction.location, functionName);
            localLabels_[doneLabel] = code_.size();
            storeResult(instruction);
            return;
        }
        if (op == Opcode::DeferPush) {
            if (instruction.operands.empty() || instruction.siteId.empty()) {
                throw std::runtime_error(
                    "native backend: malformed deferred call instruction");
            }
            const auto found = deferredSiteIndices_.find(instruction.siteId);
            if (found == deferredSiteIndices_.end()) {
                throw std::runtime_error(
                    "native backend: missing deferred call metadata for '" +
                    instruction.siteId + "'");
            }
            const DeferredSite& site = deferredSites_[found->second];
            if (site.arguments.size() + 1 != instruction.operands.size()) {
                throw std::runtime_error(
                    "native backend: deferred call argument count changed");
            }
            for (std::size_t i = 0; i < site.arguments.size(); ++i) {
                loadValue(instruction.operands[i + 1], RAX);
                movStore(slot(site.argumentSlots[i]), RAX);
            }
            movImm(RAX, 1);
            movStore(slot(site.flagSlot), RAX);
            return;
        }
        if (op == Opcode::StructNew) {
            requireOperands(instruction, 1);
            const zplus::ir::StructType* structure =
                module_.findStructType(instruction.operands[0].name);
            if (!structure) {
                throw std::runtime_error(
                    "native backend: unknown struct type '" +
                    instruction.operands[0].name + "'");
            }
            const std::size_t typeId =
                module_.structTypeId(instruction.operands[0].name);
            if (typeId == 0) {
                throw std::runtime_error(
                    "native backend: unknown struct type '" +
                    instruction.operands[0].name + "'");
            }
            const std::size_t count = instruction.operands.size() - 1;
            if (count != structure->fields.size()) {
                throw std::runtime_error(
                    "native backend: struct field count does not match its "
                    "precise GC layout");
            }
            const std::int32_t payloadOffset = windowsAbi_ ? 32 : 0;
            if (count > static_cast<std::size_t>(
                    (std::numeric_limits<std::int32_t>::max() - payloadOffset) /
                    static_cast<std::int32_t>(sizeof(std::uint64_t)))) {
                throw std::runtime_error("native backend: struct has too many fields");
            }
            for (std::size_t i = 0; i < count; ++i) {
                loadValue(instruction.operands[i + 1], RAX);
                movStoreRspDisp(
                    payloadOffset + static_cast<std::int32_t>(
                        i * sizeof(std::uint64_t)), RAX);
            }
            movImm(windowsAbi_ ? RCX : RDI, typeId);
            leaRsp(windowsAbi_ ? RDX : RSI, payloadOffset);
            movImm(windowsAbi_ ? R8 : RDX, count);
            if (windowsAbi_) {
                const std::vector<Type> fieldTypes =
                    instantiatedStructFieldTypes(
                        *structure, instruction.resultType);
                leaRip(
                    R9,
                    addString(managedReferenceMaskForTypes(fieldTypes)));
            }
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedStruct, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            if (!windowsAbi_) emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Member) {
            requireOperands(instruction, 2);
            if (errorBindings_.contains(instruction.operands[0].name) &&
                instruction.operands[1].name == "message") {
                loadValue(instruction.operands[0], RAX);
                storeResult(instruction);
                return;
            }
            const auto [structure, fieldIndex] =
                structField(instruction.operands[0], instruction.operands[1]);
            (void)structure;
            loadValue(instruction.operands[0], windowsAbi_ ? RCX : RDI);
            movImm(windowsAbi_ ? RDX : RSI, fieldIndex);
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedStructGet, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            if (!windowsAbi_) emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::MemberStore) {
            requireOperands(instruction, 3);
            const auto [structure, fieldIndex] =
                structField(instruction.operands[0], instruction.operands[1]);
            loadValue(instruction.operands[0], windowsAbi_ ? RCX : RDI);
            movImm(windowsAbi_ ? RDX : RSI, fieldIndex);
            loadValue(instruction.operands[2], windowsAbi_ ? R8 : RDX);
            if (windowsAbi_) {
                const std::vector<Type> fieldTypes =
                    instantiatedStructFieldTypes(
                        *structure, instruction.operands[0].type);
                movImm(
                    R9,
                    managedReferenceKind(fieldTypes[fieldIndex]));
            }
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedStructSet, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Is) {
            requireOperands(instruction, 2);
            const std::size_t typeId =
                module_.structTypeId(instruction.operands[1].name);
            if (typeId == 0) {
                throw std::runtime_error(
                    "native backend: unknown struct type '" +
                    instruction.operands[1].name + "'");
            }
            loadValue(instruction.operands[0], windowsAbi_ ? RCX : RDI);
            movImm(windowsAbi_ ? RDX : RSI, typeId);
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedStructIsType, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Freeze || op == Opcode::Param) return;
        if (op == Opcode::Alloc) {
            requireOperands(instruction, 1);
            return;
        }
        if (op == Opcode::AddressOf) {
            requireOperands(instruction, 1);
            if (instruction.operands[0].kind != Value::Kind::Identifier) {
                throw std::runtime_error(
                    "native backend: address-of operand must be an identifier");
            }
            const std::string& name = instruction.operands[0].name;
            if (const auto aggregate = aggregateStorage_.find(name);
                aggregate != aggregateStorage_.end()) {
                movLoad(RAX, aggregate->second.addressSlot);
            } else if (const auto global = globalOffsets_.find(name);
                       global != globalOffsets_.end()) {
                leaRip(RAX, global->second);
            } else {
                allocateSlot(name);
                leaRbp(RAX, slot(name));
            }
            storeResult(instruction);
            return;
        }
        if (op == Opcode::StoreIndirect) {
            requireOperands(instruction, 2);
            if (instruction.operands[0].type.kind != TypeKind::Pointer ||
                !instruction.operands[0].type.elementType) {
                throw std::runtime_error(
                    "native backend: indirect store requires a typed pointer");
            }
            const Type& pointeeType =
                *instruction.operands[0].type.elementType;
            const zplus::ir::StructType* pointeeStruct =
                pointeeType.kind == TypeKind::Custom
                    ? module_.findStructType(pointeeType.name)
                    : nullptr;
            if ((pointeeType.kind == TypeKind::Array &&
                 pointeeType.fixedArrayLength.has_value()) ||
                (pointeeStruct && pointeeStruct->nativeLayout)) {
                throw std::runtime_error(
                    "native backend: inline aggregate stores must be lowered as memory copies");
            }
            const TypeKind valueType = pointeeType.kind;
            loadValue(instruction.operands[0], R10);
            if (valueType == TypeKind::Number) {
                loadXmmValue(instruction.operands[1], 0);
                emit8(0xF2);
                rex(false, 0, R10);
                emit8(0x0F);
                emit8(0x11);
                modrm(0, 0, R10);
                return;
            }
            loadValue(instruction.operands[1], RAX);
            const unsigned width =
                zplus::semantic::isIntegerType(valueType)
                    ? zplus::semantic::integerWidthBits(valueType)
                    : valueType == TypeKind::Boolean ? 8 : 64;
            if (width == 8) {
                rex(false, RAX, R10);
                emit8(0x88);
            } else {
                if (width == 16) emit8(0x66);
                rex(width == 64, RAX, R10);
                emit8(0x89);
            }
            modrm(0, RAX, R10);
            return;
        }
        if (op == Opcode::PointerCast) {
            requireOperands(instruction, 1);
            loadValue(instruction.operands[0], RAX);
            storeResult(instruction);
            return;
        }
        if (op == Opcode::Move || op == Opcode::Load) {
            requireOperands(instruction, 1);
            if (op == Opcode::Load &&
                instruction.operands[0].type.kind == TypeKind::Pointer &&
                instruction.operands[0].type.elementType) {
                const Type& pointeeType =
                    *instruction.operands[0].type.elementType;
                const zplus::ir::StructType* pointeeStruct =
                    pointeeType.kind == TypeKind::Custom
                        ? module_.findStructType(pointeeType.name)
                        : nullptr;
                if ((pointeeType.kind == TypeKind::Array &&
                     pointeeType.fixedArrayLength.has_value()) ||
                    (pointeeStruct && pointeeStruct->nativeLayout)) {
                    throw std::runtime_error(
                        "native backend: inline aggregate loads require address-based access");
                }
                loadValue(instruction.operands[0], RAX);
                const TypeKind valueType =
                    instruction.operands[0].type.elementType->kind;
                if (valueType == TypeKind::Number) {
                    emit8(0xF2);
                    emit8(0x0F);
                    emit8(0x10);
                    modrm(0, 0, RAX);
                    storeXmmResult(instruction, 0);
                    return;
                }
                const unsigned width =
                    zplus::semantic::isIntegerType(valueType)
                        ? zplus::semantic::integerWidthBits(valueType)
                        : valueType == TypeKind::Boolean ? 8 : 64;
                if (width == 8 || width == 16) {
                    rex(true, RAX, RAX);
                    emit8(0x0F);
                    const bool signExtend =
                        zplus::semantic::isSignedIntegerType(valueType);
                    emit8(width == 8
                        ? (signExtend ? 0xBE : 0xB6)
                        : (signExtend ? 0xBF : 0xB7));
                    modrm(0, RAX, RAX);
                } else if (width == 32 &&
                           zplus::semantic::isSignedIntegerType(valueType)) {
                    rex(true, RAX, RAX);
                    emit8(0x63);
                    modrm(0, RAX, RAX);
                } else if (width == 32) {
                    emit8(0x8B);
                    modrm(0, RAX, RAX);
                } else {
                    rex(true, RAX, RAX);
                    emit8(0x8B);
                    modrm(0, RAX, RAX);
                }
                storeResult(instruction);
                return;
            }
            if (isNumeric(instruction.operands[0]) ||
                (!instruction.result.empty() &&
                 isNumericName(instruction.result))) {
                loadXmmValue(instruction.operands[0], 0);
                storeXmmResult(instruction, 0);
                return;
            }
            loadValue(instruction.operands[0], RAX);
            storeResult(instruction);
            return;
        }
        if (op == Opcode::Store) {
            requireOperands(instruction, 2);
            const std::string& targetName =
                instruction.operands[0].name;
            if (const auto aggregate = aggregateStorage_.find(targetName);
                aggregate != aggregateStorage_.end()) {
                Value destination{targetName, Value::Kind::Identifier};
                destination.type = Type::pointer(aggregate->second.type);
                Value size{std::to_string(aggregate->second.size),
                           Value::Kind::Number};
                size.type = Type::usize();
                size.numericValue = static_cast<double>(aggregate->second.size);
                size.hasNumericValue = true;
                Instruction copy{
                    Opcode::Call, {},
                    {Value{"__zp_memmove", Value::Kind::Identifier},
                     destination, instruction.operands[1], size}};
                copy.location = instruction.location;
                if (!emitFreestandingIntrinsic(copy, "__zp_memmove")) {
                    throw std::runtime_error(
                        "native backend: aggregate assignment requires memmove support");
                }
                return;
            }
            if (isNumericName(instruction.operands[0].name) ||
                isNumeric(instruction.operands[1])) {
                loadXmmValue(instruction.operands[1], 0);
                storeXmmVariable(instruction.operands[0].name, 0);
                return;
            }
            loadValue(instruction.operands[1], RAX);
            storeVariable(instruction.operands[0].name, RAX);
            const std::string& source = instruction.operands[1].name;
            const auto useCount = temporaryUseCounts_.find(source);
            if (usesManagedMemory_ &&
                source.starts_with('%') &&
                stringSlots_.contains(source) &&
                useCount != temporaryUseCounts_.end() &&
                useCount->second == 1) {
                movStoreZero(slot(source));
            }
            return;
        }
        if (op == Opcode::Add || op == Opcode::Sub || op == Opcode::Mul || op == Opcode::Div || op == Opcode::Mod ||
            op == Opcode::BitAnd || op == Opcode::BitOr || op == Opcode::BitXor ||
            op == Opcode::ShiftLeft || op == Opcode::ShiftRight || op == Opcode::And || op == Opcode::Or ||
            zplus::ir::isComparisonOpcode(op)) {
            requireOperands(instruction, 2);
            if (inferredType(instruction.operands[0]) == "unknown" ||
                inferredType(instruction.operands[1]) == "unknown") {
                throw std::runtime_error(
                    "native backend: operation '" +
                    std::string(zplus::ir::opcodeToString(op)) +
                    "' uses unknown value '" + instruction.operands[0].name +
                    "' (" + inferredType(instruction.operands[0]) + ") or '" +
                    instruction.operands[1].name + "' (" +
                    inferredType(instruction.operands[1]) + ")");
            }
            const bool leftPointer =
                instruction.operands[0].type.kind == TypeKind::Pointer;
            const bool rightPointer =
                instruction.operands[1].type.kind == TypeKind::Pointer;
            if ((op == Opcode::Add || op == Opcode::Sub) &&
                (leftPointer || rightPointer)) {
                if (leftPointer && rightPointer) {
                    if (op != Opcode::Sub) {
                        throw std::runtime_error(
                            "native backend: adding two pointers is invalid");
                    }
                    const std::size_t stride =
                        pointerElementSize(instruction.operands[0].type);
                    loadValue(instruction.operands[0], RAX);
                    loadValue(instruction.operands[1], R10);
                    binary(0x29, RAX, R10);
                    if (stride != 1) {
                        movImm(R10, stride);
                        emit8(0x48); emit8(0x99);
                        rex(true, 7, R10);
                        emit8(0xF7);
                        modrm(3, 7, R10);
                    }
                    storeResult(instruction);
                    return;
                }
                if (op == Opcode::Sub && !leftPointer) {
                    throw std::runtime_error(
                        "native backend: integer minus pointer is invalid");
                }
                const Value& pointerValue =
                    leftPointer ? instruction.operands[0]
                                : instruction.operands[1];
                const std::size_t stride = pointerElementSize(pointerValue.type);
                const std::uint8_t baseRegister = leftPointer ? RAX : R10;
                const std::uint8_t offsetRegister = leftPointer ? R10 : RAX;
                loadValue(instruction.operands[0], RAX);
                loadValue(instruction.operands[1], R10);
                if (stride != 1) {
                    movImm(R11, stride);
                    imul(offsetRegister, R11);
                }
                if (op == Opcode::Sub) {
                    binary(0x29, baseRegister, offsetRegister);
                } else {
                    binary(0x01, baseRegister, offsetRegister);
                }
                storeResult(instruction, baseRegister);
                return;
            }
            if (op == Opcode::Add &&
                (isStringValue(instruction.operands[0]) || isStringValue(instruction.operands[1]))) {
                if (!isStringValue(instruction.operands[0]) ||
                    !isStringValue(instruction.operands[1])) {
                    throw std::runtime_error(
                        "native backend: string concatenation requires two strings"
                    );
                }
                const std::uint8_t firstArgument = windowsAbi_ ? RCX : RDI;
                const std::uint8_t secondArgument = windowsAbi_ ? RDX : RSI;
                loadValue(instruction.operands[0], firstArgument);
                loadValue(instruction.operands[1], secondArgument);
                emitImportCall(
                    windowsAbi_ ? "zpg_concat" :
                        runtimeSymbol(RuntimeAbiKind::ManagedString, false),
                    windowsAbi_ ? "zgraphics_runtime.dll" :
                        "libzplus_input_runtime.so");
                if (windowsAbi_) {
                    usesZGraphicsRuntime_ = true;
                } else {
                    usesInputRuntime_ = true;
                }
                usesManagedMemory_ = true;
                storeResult(instruction);
                emitExceptionDispatch(functionName);
                return;
            }
            if (zplus::ir::isComparisonOpcode(op) &&
                (isStringValue(instruction.operands[0]) || isStringValue(instruction.operands[1]))) {
                if (!isStringValue(instruction.operands[0]) ||
                    !isStringValue(instruction.operands[1])) {
                    throw std::runtime_error(
                        "native string comparison requires two strings");
                }
                const std::uint8_t firstArgument = windowsAbi_ ? RCX : RDI;
                const std::uint8_t secondArgument = windowsAbi_ ? RDX : RSI;
                loadValue(instruction.operands[0], firstArgument);
                loadValue(instruction.operands[1], secondArgument);
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::ManagedStringCompare, windowsAbi_),
                    windowsAbi_ ? "zgraphics_runtime.dll" :
                        "libzplus_input_runtime.so");
                movImm(R10, 0);
                cmp(RAX, R10);
                setCondition(comparisonCondition(op));
                usesManagedMemory_ = true;
                if (windowsAbi_) {
                    usesZGraphicsRuntime_ = true;
                } else {
                    usesInputRuntime_ = true;
                }
                storeResult(instruction);
                emitExceptionDispatch(functionName);
                return;
            }
            if (zplus::ir::isComparisonOpcode(op)) {
                const std::string leftType = inferredType(instruction.operands[0]);
                const std::string rightType = inferredType(instruction.operands[1]);
                if (!arrayElementType(leftType).empty() ||
                    !arrayElementType(rightType).empty()) {
                    throw std::runtime_error(
                        "native backend does not support array comparison");
                }
                if (leftType == "number" && rightType == "number") {
                    emitFloatingComparison(instruction, op);
                    return;
                }
                if ((leftType == "number" && rightType == "int") ||
                    (leftType == "int" && rightType == "number")) {
                    emitFloatingComparison(instruction, op);
                    return;
                }
            }
            if ((op == Opcode::BitAnd || op == Opcode::BitOr || op == Opcode::BitXor ||
                 op == Opcode::ShiftLeft || op == Opcode::ShiftRight) &&
                isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1])) {
                const std::uint8_t left =
                    loadXmmOperand(instruction.operands[0], 0);
                const std::uint8_t right =
                    loadXmmOperand(instruction.operands[1], 1);
                convertXmmToSignedInteger(RAX, left);
                convertXmmToSignedInteger(R10, right);
                if (op == Opcode::BitAnd) binary(0x21, RAX, R10);
                else if (op == Opcode::BitOr) binary(0x09, RAX, R10);
                else if (op == Opcode::BitXor) binary(0x31, RAX, R10);
                else {
                    movReg(RCX, R10);
                    rex(true, op == Opcode::ShiftLeft ? 4 : 7, RAX);
                    emit8(0xD3);
                    modrm(3, op == Opcode::ShiftLeft ? 4 : 7, RAX);
                }
                const auto allocated =
                    xmmRegisters_.find(instruction.result);
                const std::uint8_t destination = allocated ==
                        xmmRegisters_.end()
                    ? 0
                    : allocated->second;
                convertSignedIntegerToXmm(destination, RAX);
                if (allocated == xmmRegisters_.end()) {
                    storeXmmResult(instruction, destination);
                }
                return;
            }
            if (isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1]) &&
                (op == Opcode::Add || op == Opcode::Sub || op == Opcode::Mul || op == Opcode::Div)) {
                const std::uint8_t opcode =
                    op == Opcode::Add ? 0x58 : op == Opcode::Sub ? 0x5C :
                    op == Opcode::Mul ? 0x59 : 0x5E;
                if (emitAllocatedXmmBinary(instruction, opcode)) return;
                loadXmmValue(instruction.operands[0], 0);
                loadXmmValue(instruction.operands[1], 1);
                xmmBinary(opcode, 0, 1);
                storeXmmResult(instruction, 0);
                return;
            }
            if ((inferredType(instruction.operands[0]) == "number" &&
                 inferredType(instruction.operands[1]) == "int") ||
                (inferredType(instruction.operands[0]) == "int" &&
                 inferredType(instruction.operands[1]) == "number")) {
                if (op == Opcode::Add || op == Opcode::Sub ||
                    op == Opcode::Mul || op == Opcode::Div) {
                    const std::uint8_t opcode =
                        op == Opcode::Add ? 0x58 : op == Opcode::Sub ? 0x5C :
                        op == Opcode::Mul ? 0x59 : 0x5E;
                    loadXmmValue(instruction.operands[0], 0);
                    loadXmmValue(instruction.operands[1], 1);
                    xmmBinary(opcode, 0, 1);
                    storeXmmResult(instruction, 0);
                    return;
                }
                if (op == Opcode::Mod) {
                    emitFloatingRemainder(instruction, functionName);
                    return;
                }
            }
            if (op == Opcode::Mod && isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1])) {
                emitFloatingRemainder(instruction, functionName);
                return;
            }
            const TypeKind leftIntegerKind = integerType(instruction.operands[0]);
            const TypeKind rightIntegerKind = integerType(instruction.operands[1]);
            if (zplus::semantic::isIntegerType(leftIntegerKind) ||
                zplus::semantic::isIntegerType(rightIntegerKind)) {
                TypeKind commonKind = zplus::semantic::isIntegerType(leftIntegerKind)
                    ? leftIntegerKind
                    : rightIntegerKind;
                if (zplus::semantic::isIntegerType(leftIntegerKind) &&
                    zplus::semantic::isIntegerType(rightIntegerKind)) {
                    commonKind =
                        zplus::semantic::commonIntegerType(
                            Type(leftIntegerKind),
                            Type(rightIntegerKind)).kind;
                }
                loadValueAsInteger(
                    instruction.operands[0], RAX, commonKind);
                loadValueAsInteger(
                    instruction.operands[1], R10, commonKind);
            } else {
                loadValue(instruction.operands[0], RAX);
                loadValue(instruction.operands[1], R10);
            }
            if (op == Opcode::Add) binary(0x01, RAX, R10);
            else if (op == Opcode::Sub) binary(0x29, RAX, R10);
            else if (op == Opcode::Mul) imul(RAX, R10);
            else if (op == Opcode::Div || op == Opcode::Mod) {
                const std::string zeroLabel =
                    "__integer_division_zero_" +
                    std::to_string(uniqueLabel_++);
                const std::string validDivisorLabel =
                    "__integer_division_valid_" +
                    std::to_string(uniqueLabel_++);
                testRegister(R10);
                emitJump(0x84, zeroLabel);
                emitJump(0xFF, validDivisorLabel);
                localLabels_[zeroLabel] = code_.size();
                emitRuntimeFailure("integer division by zero",
                                   instruction.location, functionName);
                localLabels_[validDivisorLabel] = code_.size();
                if (zplus::semantic::isIntegerType(
                        instruction.resultType.kind) &&
                    !zplus::semantic::isSignedIntegerType(
                        instruction.resultType.kind)) {
                    emit8(0x31); emit8(0xD2);
                    rex(true, 6, R10);
                    emit8(0xF7);
                    modrm(3, 6, R10);
                } else {
                    emit8(0x48); emit8(0x99);
                    rex(true, 7, R10);
                    emit8(0xF7);
                    modrm(3, 7, R10);
                }
                if (op == Opcode::Mod) movReg(RAX, RDX);
            } else if (op == Opcode::BitAnd || op == Opcode::And) binary(0x21, RAX, R10);
            else if (op == Opcode::BitOr || op == Opcode::Or) binary(0x09, RAX, R10);
            else if (op == Opcode::BitXor) binary(0x31, RAX, R10);
            else if (op == Opcode::ShiftLeft || op == Opcode::ShiftRight) {
                const bool fixedWidthShift =
                    zplus::semantic::isIntegerType(
                        instruction.resultType.kind) &&
                    instruction.resultType.kind != TypeKind::Int;
                std::string invalidShiftLabel;
                std::string validShiftLabel;
                if (fixedWidthShift) {
                    invalidShiftLabel = "__fixed_shift_invalid_" +
                        std::to_string(uniqueLabel_++);
                    validShiftLabel = "__fixed_shift_valid_" +
                        std::to_string(uniqueLabel_++);
                    if (isInteger(instruction.operands[1]) &&
                        zplus::semantic::isSignedIntegerType(
                            integerType(instruction.operands[1]))) {
                        testRegister(R10);
                        emitJump(0x88, invalidShiftLabel);
                    }
                    movImm(R11,
                        zplus::semantic::integerWidthBits(
                            instruction.resultType.kind));
                    cmp(R10, R11);
                    emitJump(0x83, invalidShiftLabel);
                }
                movReg(RCX, R10);
                const std::uint8_t group = op == Opcode::ShiftLeft
                    ? 4
                    : isUnsignedInteger(instruction.operands[0]) ? 5 : 7;
                rex(true, group, RAX);
                emit8(0xD3);
                modrm(3, group, RAX);
                if (fixedWidthShift) {
                    emitJump(0xFF, validShiftLabel);
                    localLabels_[invalidShiftLabel] = code_.size();
                    emitRuntimeFailure(
                        "fixed-width integer shift count is out of range",
                        instruction.location, functionName);
                    localLabels_[validShiftLabel] = code_.size();
                }
            } else {
                cmp(RAX, R10);
                setCondition(comparisonCondition(
                    op,
                    instruction.operands[0].type.kind == TypeKind::Pointer ||
                        instruction.operands[1].type.kind == TypeKind::Pointer ||
                        isUnsignedCommonInteger(
                            instruction.operands[0],
                            instruction.operands[1])));
            }
            storeResult(instruction);
            return;
        }
        if (op == Opcode::Pos || op == Opcode::Neg || op == Opcode::Not || op == Opcode::BitNot) {
            requireOperands(instruction, 1);
            if (inferredType(instruction.operands[0]) == "unknown") {
                throw std::runtime_error(
                    "native backend: operations on unknown values are unsupported");
            }
            if ((op == Opcode::Pos || op == Opcode::Neg) &&
                instruction.resultType.kind == TypeKind::Number) {
                const auto allocated =
                    xmmRegisters_.find(instruction.result);
                const std::uint8_t destination = allocated ==
                        xmmRegisters_.end()
                    ? 0
                    : allocated->second;
                const std::uint8_t source =
                    loadXmmOperand(instruction.operands[0], destination);
                if (source != destination) {
                    xmmMove(destination, source);
                }
                if (op == Opcode::Neg) {
                    gprMoveFromXmm(RAX, destination);
                    movImm(R10, 0x8000000000000000ULL);
                    binary(0x31, RAX, R10);
                    xmmMoveFromGpr(destination, RAX);
                }
                if (allocated == xmmRegisters_.end()) {
                    storeXmmResult(instruction, destination);
                }
                return;
            }
            if (op == Opcode::BitNot && isNumeric(instruction.operands[0])) {
                const std::uint8_t source =
                    loadXmmOperand(instruction.operands[0], 0);
                convertXmmToSignedInteger(RAX, source);
                emit8(0x48); emit8(0xF7); emit8(0xD0);
                const auto allocated =
                    xmmRegisters_.find(instruction.result);
                const std::uint8_t destination = allocated ==
                        xmmRegisters_.end()
                    ? 0
                    : allocated->second;
                convertSignedIntegerToXmm(destination, RAX);
                if (allocated == xmmRegisters_.end()) {
                    storeXmmResult(instruction, destination);
                }
                return;
            }
            loadValue(instruction.operands[0], RAX);
            if (op == Opcode::Neg) {
                emit8(0x48); emit8(0xF7); emit8(0xD8);
            } else if (op == Opcode::Not) {
                emit8(0x48); emit8(0x83); emit8(0xF0); emit8(1);
            } else if (op == Opcode::BitNot) {
                emit8(0x48); emit8(0xF7); emit8(0xD0);
            }
            storeResult(instruction);
            return;
        }
        if (op == Opcode::PreInc || op == Opcode::PostInc || op == Opcode::PreDec || op == Opcode::PostDec || op == Opcode::Dec) {
            requireOperands(instruction, 1);
            if (inferredType(instruction.operands[0]) == "unknown") {
                throw std::runtime_error(
                    "native backend: operations on unknown values are unsupported");
            }
            if (isNumeric(instruction.operands[0])) {
                const bool post = op == Opcode::PostInc || op == Opcode::PostDec;
                const bool decrement = op == Opcode::PreDec || op == Opcode::PostDec || op == Opcode::Dec;
                loadXmmVariable(instruction.operands[0].name, 0);
                if (post) storeXmmResult(instruction, 0);
                movImm(RAX, std::bit_cast<std::uint64_t>(1.0));
                xmmMoveFromGpr(1, RAX);
                xmmBinary(decrement ? 0x5C : 0x58, 0, 1);
                storeXmmVariable(instruction.operands[0].name, 0);
                if (!post && op != Opcode::Dec) storeXmmResult(instruction, 0);
                return;
            }
            loadVariable(instruction.operands[0].name, RAX);
            if (op == Opcode::PostInc || op == Opcode::PostDec) movReg(R10, RAX);
            emit8(0x48); emit8(0xFF);
            modrm(3, (op == Opcode::PreDec || op == Opcode::PostDec || op == Opcode::Dec) ? 1 : 0, RAX);
            storeVariable(instruction.operands[0].name, RAX);
            if (op == Opcode::PreInc || op == Opcode::PreDec || op == Opcode::PostInc || op == Opcode::PostDec) {
                storeResult(instruction, (op == Opcode::PostInc || op == Opcode::PostDec) ? R10 : RAX);
            }
            return;
        }
        if (zplus::ir::isCompoundAssignmentOpcode(op)) {
            requireOperands(instruction, 2);
            if (inferredType(instruction.operands[0]) == "unknown" ||
                inferredType(instruction.operands[1]) == "unknown") {
                throw std::runtime_error(
                    "native backend: operations on unknown values are unsupported");
            }
            if (op == Opcode::AddAssign &&
                (isStringValue(instruction.operands[0]) ||
                 isStringValue(instruction.operands[1]))) {
                if (!windowsAbi_ || !isStringValue(instruction.operands[0]) ||
                    !isStringValue(instruction.operands[1])) {
                    throw std::runtime_error(
                        "native backend: string concatenation assignment requires two "
                        "strings and the Windows x64 runtime");
                }
                loadVariable(instruction.operands[0].name, RCX);
                loadValue(instruction.operands[1], RDX);
                emitImportCall("zpg_concat", "zgraphics_runtime.dll");
                usesManagedMemory_ = true;
                storeVariable(instruction.operands[0].name, RAX);
                emitExceptionDispatch(functionName);
                return;
            }
            if ((op == Opcode::AddAssign || op == Opcode::SubAssign ||
                 op == Opcode::MulAssign || op == Opcode::DivAssign) &&
                isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1])) {
                loadXmmVariable(instruction.operands[0].name, 0);
                const std::uint8_t right =
                    loadXmmOperand(instruction.operands[1], 1);
                const std::uint8_t opcode =
                    op == Opcode::AddAssign ? 0x58 : op == Opcode::SubAssign ? 0x5C :
                    op == Opcode::MulAssign ? 0x59 : 0x5E;
                xmmBinary(opcode, 0, right);
                storeXmmVariable(instruction.operands[0].name, 0);
                return;
            }
            if (op == Opcode::ModAssign &&
                isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1])) {
                emitFloatingRemainder(instruction, functionName);
                return;
            }
            if ((op == Opcode::AndAssign || op == Opcode::OrAssign ||
                 op == Opcode::XorAssign || op == Opcode::ShiftLeftAssign ||
                 op == Opcode::ShiftRightAssign) &&
                isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1])) {
                loadXmmVariable(instruction.operands[0].name, 0);
                loadXmmValue(instruction.operands[1], 1);
                convertXmmToSignedInteger(RAX, 0);
                convertXmmToSignedInteger(R10, 1);
                if (op == Opcode::AndAssign) binary(0x21, RAX, R10);
                else if (op == Opcode::OrAssign) binary(0x09, RAX, R10);
                else if (op == Opcode::XorAssign) binary(0x31, RAX, R10);
                else {
                    movReg(RCX, R10);
                    rex(true, op == Opcode::ShiftLeftAssign ? 4 : 7, RAX);
                    emit8(0xD3);
                    modrm(3, op == Opcode::ShiftLeftAssign ? 4 : 7, RAX);
                }
                convertSignedIntegerToXmm(0, RAX);
                storeXmmVariable(instruction.operands[0].name, 0);
                return;
            }
            loadVariable(instruction.operands[0].name, RAX);
            loadValue(instruction.operands[1], R10);
            if (op == Opcode::AddAssign) binary(0x01, RAX, R10);
            else if (op == Opcode::SubAssign) binary(0x29, RAX, R10);
            else if (op == Opcode::MulAssign) imul(RAX, R10);
            else if (op == Opcode::DivAssign || op == Opcode::ModAssign) {
                emit8(0x48); emit8(0x99);
                rex(true, 7, R10); emit8(0xF7); modrm(3, 7, R10);
                if (op == Opcode::ModAssign) movReg(RAX, RDX);
            } else if (op == Opcode::AndAssign) binary(0x21, RAX, R10);
            else if (op == Opcode::OrAssign) binary(0x09, RAX, R10);
            else if (op == Opcode::XorAssign) binary(0x31, RAX, R10);
            else if (op == Opcode::ShiftLeftAssign || op == Opcode::ShiftRightAssign) {
                movReg(RCX, R10);
                rex(true, op == Opcode::ShiftLeftAssign ? 4 : 7, RAX);
                emit8(0xD3);
                modrm(3, op == Opcode::ShiftLeftAssign ? 4 : 7, RAX);
            } else {
                throw std::runtime_error(
                    "native backend: unsupported IR opcode '" +
                    std::string(zplus::ir::opcodeToString(op)) + "'");
            }
            storeVariable(instruction.operands[0].name, RAX);
            return;
        }
        if (op == Opcode::FunctionRef) {
            requireOperands(instruction, 1);
            if (windowsAbi_ &&
                instruction.operands[0].name.starts_with("__zp_lambda_")) {
                throw std::runtime_error(
                    "native backend: lambda values are not implemented");
            }
            const std::string& targetName = instruction.operands[0].name;
            if (!module_.findFunction(targetName) && allowExternalFunctions_) {
                // External address fixups are represented in object mode.
            } else if (!module_.findFunction(targetName)) {
                throw std::runtime_error(
                    "native backend: unknown function reference '" + targetName + "'");
            }
            const Function* target = module_.findFunction(targetName);
            const std::string addressTarget =
            target && !target->externalName.empty()
                    ? target->externalName
                    : targetName;
            X64Encoder encoder(code_);
            const std::size_t displacementOffset =
                encoder.emitLeaRipRaxPlaceholder();
            addressFixups_.push_back(
                {displacementOffset, addressTarget});
            storeResult(instruction);
            return;
        }
        if (op == Opcode::ClosureCreate) {
            if (windowsAbi_ && instruction.scopeDepth > 0) {
                throw std::runtime_error(
                    "native backend: closures in nested scopes are unsupported");
            }
            requireOperands(instruction, 1);
            const auto target = std::find_if(
                module_.functions.begin(), module_.functions.end(),
                [&instruction](const Function& candidate) {
                    return candidate.name == instruction.operands[0].name;
                });
            if (target == module_.functions.end() ||
                !target->name.starts_with("__zp_lambda_")) {
                throw std::runtime_error(
                    "native backend: closure IR references an invalid lambda function");
            }
            const std::size_t captureCount = instruction.operands.size() - 1;
            if (target->requiredParameterCount > target->parameters.size() ||
                captureCount != target->parameters.size() -
                    target->requiredParameterCount) {
                throw std::runtime_error(
                    "native backend: closure capture layout does not match its lambda");
            }
            if (captureCount != 0) {
                for (std::size_t index = 0; index < captureCount; ++index) {
                    loadValue(instruction.operands[index + 1], RAX);
                    const std::string scratchName =
                        std::string(kClosureCaptureScratchPrefix) +
                        std::to_string(index);
                    movStore(slot(scratchName), RAX);
                }
                leaRbp(
                    windowsAbi_ ? RDX : RSI,
                    slot(std::string(kClosureCaptureScratchPrefix) + "0"));
            } else {
                movImm(windowsAbi_ ? RDX : RSI, 0);
            }
            const std::size_t functionIndex =
                static_cast<std::size_t>(
                    std::distance(module_.functions.begin(), target));
            movImm(windowsAbi_ ? RCX : RDI,
                   static_cast<std::int64_t>(functionIndex));
            movImm(windowsAbi_ ? R8 : RDX,
                   static_cast<std::int64_t>(captureCount));
            if (windowsAbi_) {
                std::vector<Type> captureTypes;
                captureTypes.reserve(captureCount);
                for (std::size_t index = 0; index < captureCount; ++index) {
                    captureTypes.push_back(target->parameters[index].type);
                }
                leaRip(
                    R9,
                    addString(managedReferenceMaskForTypes(captureTypes)));
            }
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedClosure, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (windowsAbi_) {
                usesZGraphicsRuntime_ = true;
            } else {
                usesInputRuntime_ = true;
            }
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Call || op == Opcode::CallIndirect) {
            emitCallInstruction(instruction, functionName);
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Array) {
            const std::int32_t payloadOffset = windowsAbi_ ? 32 : 0;
            if (instruction.operands.size() >
                static_cast<std::size_t>(
                    (std::numeric_limits<std::int32_t>::max() - payloadOffset) /
                    static_cast<std::int32_t>(sizeof(std::uint64_t)))) {
                throw std::runtime_error("native backend: array literal is too large");
            }
            for (std::size_t i = 0; i < instruction.operands.size(); ++i) {
                loadValue(instruction.operands[i], RAX);
                movStoreRspDisp(
                    payloadOffset + static_cast<std::int32_t>(
                        i * sizeof(std::uint64_t)), RAX);
            }
            leaRsp(windowsAbi_ ? RCX : RDI, payloadOffset);
            movImm(windowsAbi_ ? RDX : RSI, instruction.operands.size());
            if (windowsAbi_) {
                leaRip(
                    R8,
                    addString(
                        managedReferenceMaskForValues(instruction.operands)));
            }
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedArray, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (!windowsAbi_) usesInputRuntime_ = true;
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Index) {
            requireOperands(instruction, 2);
            if (instruction.operands.size() != 2) {
                throw std::runtime_error("native backend: malformed array index IR");
            }
            loadValue(instruction.operands[0], windowsAbi_ ? RCX : RDI);
            loadValue(instruction.operands[1], windowsAbi_ ? RDX : RSI);
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedArrayGet, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (!windowsAbi_) usesInputRuntime_ = true;
            storeResult(instruction);
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::IndexStore) {
            requireOperands(instruction, 3);
            if (instruction.operands.size() != 3) {
                throw std::runtime_error("native backend: malformed indexed assignment IR");
            }
            loadValue(instruction.operands[0], windowsAbi_ ? RCX : RDI);
            loadValue(instruction.operands[1], windowsAbi_ ? RDX : RSI);
            loadValue(instruction.operands[2], windowsAbi_ ? R8 : RDX);
            if (windowsAbi_) {
                movImm(
                    R9,
                    managedReferenceKindForValue(
                        instruction.operands[2]));
            }
            emitImportCall(
                runtimeSymbol(RuntimeAbiKind::ManagedArraySet, windowsAbi_),
                windowsAbi_ ? "zgraphics_runtime.dll" :
                    "libzplus_input_runtime.so");
            usesManagedMemory_ = true;
            if (!windowsAbi_) usesInputRuntime_ = true;
            emitExceptionDispatch(functionName);
            return;
        }
        if (op == Opcode::Select) {
            requireOperands(instruction, 3);
            const std::string falseLabel = "__select_false_" + std::to_string(uniqueLabel_++);
            const std::string endLabel = "__select_end_" + std::to_string(uniqueLabel_++);
            loadValue(instruction.operands[0], RAX);
            testRax();
            emitJump(0x84, falseLabel);
            loadValue(instruction.operands[1], RAX);
            emitJump(0xFF, endLabel);
            localLabels_[falseLabel] = code_.size();
            loadValue(instruction.operands[2], RAX);
            localLabels_[endLabel] = code_.size();
            storeResult(instruction);
            return;
        }
        if (op == Opcode::Branch) {
            requireOperands(instruction, 1);
            emitJump(0xFF, blockLabel(functionName, instruction.operands[0].name));
            return;
        }
        if (op == Opcode::ConditionalBranch) {
            requireOperands(instruction, 3);
            loadValue(instruction.operands[0], RAX);
            testRax();
            emitJump(0x85, blockLabel(functionName, instruction.operands[1].name));
            emitJump(0xFF, blockLabel(functionName, instruction.operands[2].name));
            return;
        }
        if (op == Opcode::Switch) {
            requireOperands(instruction, 2);
            if (instruction.operands.size() % 2 != 0) {
                throw std::runtime_error("native backend: malformed switch IR");
            }
            for (std::size_t i = 1; i + 1 < instruction.operands.size() - 1; i += 2) {
                loadValue(instruction.operands[0], RAX);
                loadValue(instruction.operands[i], R10);
                cmp(RAX, R10);
                emitJump(0x84, blockLabel(functionName, instruction.operands[i + 1].name));
            }
            emitJump(0xFF, blockLabel(functionName, instruction.operands.back().name));
            return;
        }
        if (op == Opcode::Ret) {
            const Function* currentFunction = module_.findFunction(functionName);
            if (currentFunction &&
                isNativeAggregateType(currentFunction->returnType)) {
                if (instruction.operands.empty()) {
                    throw std::runtime_error(
                        "native backend: aggregate return is missing its value");
                }
                const std::size_t size =
                    zplus::ir::MemoryLayoutCalculator(module_).sizeOf(
                        currentFunction->returnType);
                const bool hiddenReturn = aggregateReturnUsesHiddenPointer(
                    currentFunction->returnType);
                if (hiddenReturn) {
                    const Value destination{
                        kAggregateSretPointerSlot, Value::Kind::Identifier};
                    copyAggregateMemory(destination,
                                        instruction.operands.front(), size);
                } else {
                    const Value destination{
                        kAggregateReturnScratchSlot, Value::Kind::Identifier};
                    copyAggregateMemory(destination,
                                        instruction.operands.front(), size);
                }
                if (hiddenReturn) {
                    if (usesManagedMemory_ && !currentFunction->isInterrupt) {
                        emitManagedFrameExit();
                    }
                    movLoad(RAX, slot(kAggregateSretPointerSlot));
                } else {
                    const Value source{
                        kAggregateReturnScratchSlot, Value::Kind::Identifier};
                    if (windowsAbi_) {
                        if (size == 1 || size == 2 || size == 4 ||
                            size == 8) {
                            loadValue(source, R10);
                            movReg(R12, R10);
                        } else {
                            loadAggregateRegister(source, size, RAX);
                            movReg(R12, RAX);
                        }
                        if (usesManagedMemory_ && !currentFunction->isInterrupt) {
                            emitManagedFrameExit();
                        }
                        if (size == 1 || size == 2 || size == 4 ||
                            size == 8) {
                            loadRawMemory(RAX, R12, 0, size);
                        } else {
                            movReg(RAX, R12);
                        }
                    } else {
                        if (usesManagedMemory_ &&
                            !currentFunction->isInterrupt) {
                            emitManagedFrameExit();
                        }
                        const auto classification = classifySystemVAggregate(
                            currentFunction->returnType);
                        std::uint8_t integerIndex = 0;
                        std::uint8_t floatIndex = 0;
                        const std::uint8_t integerRegisters[2]{RAX, RDX};
                        for (std::size_t index = 0;
                             index < classification.eightbytes.size(); ++index) {
                            const std::size_t byteOffset = index * 8;
                            const std::size_t byteSize = std::min<std::size_t>(
                                8, size - byteOffset);
                            loadAggregateChunk(source, byteOffset, byteSize, RAX);
                            if (classification.eightbytes[index] ==
                                SystemVEightbyteClass::Sse) {
                                xmmMoveFromGpr(floatIndex++, RAX);
                            } else {
                                movReg(integerRegisters[integerIndex++], RAX);
                            }
                        }
                    }
                }
                emit8(0xC9);
                emit8(0xC3);
                return;
            }
            const bool numericReturn =
                currentFunction &&
                isType(currentFunction->returnType, TypeKind::Number);
            if (instruction.operands.empty()) {
                if (numericReturn) {
                    movImm(RAX, 0);
                    xmmMoveFromGpr(0, RAX);
                } else {
                    movImm(RAX, 0);
                }
            } else if (numericReturn) {
                loadXmmValue(instruction.operands[0], 0);
            } else {
                loadValue(instruction.operands[0], RAX);
            }
            if (usesManagedMemory_ &&
                !(currentFunction && currentFunction->isInterrupt)) {
                if (numericReturn) gprMoveFromXmm(RAX, 0);
                movStore(slot(kManagedReturnValueSlot), RAX);
                emitManagedFrameExit();
                movLoad(RAX, slot(kManagedReturnValueSlot));
                if (numericReturn) xmmMoveFromGpr(0, RAX);
            }
            if (currentFunction && currentFunction->isInterrupt) {
                movLoad(R11, slot(kInterruptSavedStackSlot));
                movLoad(R10, slot(kInterruptFxSaveSlot));
                emit8(0x49); emit8(0x0F); emit8(0xAE);
                modrm(0, 1, R10); // fxrstor64 [r10]
                movReg(RSP, R11);
                constexpr std::array<std::uint8_t, 15> savedRegisters{
                    RAX, RCX, RDX, RBX, RBP, RSI, RDI,
                    R8, R9, R10, R11, R12, R13, R14, R15};
                for (auto index = savedRegisters.rbegin();
                     index != savedRegisters.rend(); ++index) {
                    const std::uint8_t reg = *index;
                    if (reg >= R8) emit8(0x41);
                    emit8(static_cast<std::uint8_t>(0x58 + (reg & 7)));
                }
                if (currentFunction->parameters.size() == 1) {
                    emit8(0x48); emit8(0x83); emit8(0xC4); emit8(8);
                }
                emit8(0x48); emit8(0xCF); // iretq
            } else {
                emit8(0xC9);
                emit8(0xC3);
            }
            return;
        }
        throw std::runtime_error("native backend: unsupported IR opcode '" +
                                 std::string(zplus::ir::opcodeToString(op)) +
                                 "' in function '" + functionName + "'");
    }

    std::string blockLabel(const std::string& function, const std::string& block) const {
        return function + "::" + block;
    }

    void prepareFunction(
        const Function& function,
        zplus::ir::FunctionLiveness* preparedLiveness = nullptr
    ) {
        slots_.clear();
        xmmRegisters_.clear();
        stringSlots_.clear();
        valueTypes_.clear();
        temporaryUseCounts_.clear();
        localLabels_.clear();
        branchFixups_.clear();
        handlerSites_.clear();
        deferredSites_.clear();
        deferredSiteIndices_.clear();
        deferredByScope_.clear();
        scopeDepths_.clear();
        errorBindings_.clear();
        dynamicValues_.clear();
        aggregateStorage_.clear();
        managedRootSlots_.clear();
        rootAliasTargets_.clear();
        rootAliasSources_.clear();
        rootMaskLength_ = 0;
        rootMaskDisplacement_ = 0;
        currentRootMask_.clear();
        stackSize_ = 0;
        if (windowsAbi_) {
            bool functionHasIndirectCall = false;
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    if (instruction.opcode() == Opcode::CallIndirect ||
                        (instruction.opcode() == Opcode::Call &&
                         !instruction.operands.empty() &&
                         instruction.operands.front().name.starts_with(
                             "__zplus_binding$"))) {
                        functionHasIndirectCall = true;
                        break;
                    }
                }
            }
            if (functionHasIndirectCall) {
                allocateSlot(kFunctionValueSlot);
                allocateSlot(kFunctionIndexSlot);
                valueTypes_[kFunctionValueSlot] = "function";
                valueTypes_[kFunctionIndexSlot] = "unknown";
            }
        }
        std::size_t outgoingStackSize = windowsAbi_ ? 48 : 0;
        for (const auto& parameter : function.parameters) {
            if (isNativeAggregateType(parameter.type)) {
                allocateNativeAggregateSlot(parameter.name, parameter.type);
            } else {
                allocateSlot(parameter.name);
            }
            valueTypes_[parameter.name] =
                zplus::semantic::typeName(parameter.type);
            if (parameter.type.kind == TypeKind::Unknown) {
                dynamicValues_.insert(parameter.name);
            }
            if (isType(parameter.type, TypeKind::String) ||
                isType(parameter.type, TypeKind::Character)) {
                stringSlots_.insert(parameter.name);
            }
        }
        const bool functionHasHiddenAggregateReturn =
            aggregateReturnUsesHiddenPointer(function.returnType);
        if (functionHasHiddenAggregateReturn) {
            allocateSlot(kAggregateSretPointerSlot);
        } else if (isNativeAggregateType(function.returnType)) {
            allocateNativeAggregateSlot(
                kAggregateReturnScratchSlot, function.returnType);
        }
        for (const auto& [name, type] : globalTypes_) {
            valueTypes_.try_emplace(name, type);
            if (type == "unknown") dynamicValues_.insert(name);
        }
        bool hasLambdaFunction = false;
        std::size_t maximumLambdaCaptures = 0;
        for (const Function& candidate : module_.functions) {
            if (!candidate.name.starts_with("__zp_lambda_")) continue;
            hasLambdaFunction = true;
            if (candidate.parameters.size() >= candidate.requiredParameterCount) {
                maximumLambdaCaptures = std::max(
                    maximumLambdaCaptures,
                    candidate.parameters.size() - candidate.requiredParameterCount);
            }
        }
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::ScopePush &&
                    !instruction.scopeId.empty()) {
                    scopeDepths_[instruction.scopeId] = instruction.scopeDepth;
                }
                for (const auto& operand : instruction.operands) {
                    if (!operand.name.empty() && operand.name.front() == '%') {
                        ++temporaryUseCounts_[operand.name];
                    }
                    if (!operand.name.empty() &&
                        operand.type.kind != TypeKind::Unknown) {
                        valueTypes_.try_emplace(
                            operand.name,
                            zplus::semantic::typeName(operand.type));
                    }
                }
                if (instruction.opcode() == Opcode::Alloc && !instruction.operands.empty()) {
                    if (instruction.operands[0].type.kind == TypeKind::Unknown) {
                        valueTypes_.try_emplace(instruction.operands[0].name, "unknown");
                        dynamicValues_.insert(instruction.operands[0].name);
                    } else {
                        valueTypes_.try_emplace(
                            instruction.operands[0].name,
                            zplus::semantic::typeName(instruction.operands[0].type));
                    }
                    const bool topLevelNativeAggregate =
                        function.name == zplus::ir::kTopLevelEntryName &&
                        isNativeAggregateType(instruction.operands[0].type);
                    if (topLevelNativeAggregate ||
                        !globalOffsets_.contains(instruction.operands[0].name)) {
                        if (isNativeAggregateType(
                                instruction.operands[0].type)) {
                            allocateNativeAggregateSlot(
                                instruction.operands[0].name,
                                instruction.operands[0].type);
                        } else {
                            allocateSlot(instruction.operands[0].name);
                        }
                    }
                }
                if (!instruction.result.empty()) {
                    if (instruction.resultType.kind == TypeKind::Unknown) {
                        valueTypes_.try_emplace(instruction.result, "unknown");
                    } else {
                        valueTypes_.insert_or_assign(
                            instruction.result,
                            zplus::semantic::typeName(instruction.resultType));
                    }
                    if ((instruction.opcode() == Opcode::Call ||
                         instruction.opcode() == Opcode::CallIndirect) &&
                        isNativeAggregateType(instruction.resultType)) {
                        allocateNativeAggregateSlot(
                            instruction.result, instruction.resultType);
                    }
                }
                if (instruction.opcode() == Opcode::StructNew) {
                    const std::size_t payloadOffset = windowsAbi_ ? 32 : 0;
                    if (instruction.operands.size() > 1) {
                        const std::size_t fieldCount =
                            instruction.operands.size() - 1;
                        if (fieldCount >
                            (static_cast<std::size_t>(
                                 std::numeric_limits<std::int32_t>::max()) - payloadOffset) /
                                sizeof(std::uint64_t)) {
                            throw std::runtime_error(
                                "native backend: struct has too many fields");
                        }
                        outgoingStackSize = std::max(
                            outgoingStackSize,
                            payloadOffset + fieldCount * sizeof(std::uint64_t));
                    }
                }
                if (windowsAbi_ &&
                    (instruction.opcode() == Opcode::Call ||
                     instruction.opcode() == Opcode::CallIndirect ||
                     instruction.opcode() == Opcode::DeferPush) &&
                    instruction.operands.size() > 1) {
                    const std::size_t argumentCount = instruction.operands.size() - 1;
                    if (argumentCount > 32) {
                        throw std::runtime_error("native backend: calls may have at most 32 arguments");
                    }
                    const Function* target = module_.findFunction(
                        instruction.operands.front().name);
                    Type returnType = Type::unknown();
                    if (target) {
                        returnType = target->returnType;
                    } else if (instruction.opcode() == Opcode::CallIndirect &&
                               instruction.operands.front().type.kind ==
                                   TypeKind::Function &&
                               instruction.operands.front().type.returnType) {
                        returnType = *instruction.operands.front().type.returnType;
                    }
                    const std::size_t positions = argumentCount +
                        (aggregateReturnUsesHiddenPointer(returnType) ? 1 : 0);
                    if (positions > 4) {
                        outgoingStackSize = std::max(
                            outgoingStackSize,
                            32 + (positions - 4) * sizeof(std::uint64_t));
                    }
                }
                if (!windowsAbi_ &&
                    (instruction.opcode() == Opcode::Call ||
                     instruction.opcode() == Opcode::CallIndirect ||
                     instruction.opcode() == Opcode::DeferPush)) {
                    const std::size_t argumentCount =
                        instruction.operands.empty()
                            ? 0
                            : instruction.operands.size() - 1;
                    const Function* target = instruction.operands.empty()
                        ? nullptr
                        : module_.findFunction(instruction.operands[0].name);
                    std::vector<Type> parameterTypes;
                    Type returnType = Type::unknown();
                    if (target) {
                        returnType = target->returnType;
                        for (const Parameter& parameter : target->parameters) {
                            parameterTypes.push_back(parameter.type);
                        }
                    } else if (!instruction.operands.empty() &&
                               instruction.operands[0].type.kind ==
                                   TypeKind::Function) {
                        parameterTypes = instruction.operands[0].type.parameters;
                        if (instruction.operands[0].type.returnType) {
                            returnType =
                                *instruction.operands[0].type.returnType;
                        }
                    }
                    if (parameterTypes.size() == argumentCount) {
                        const SystemVCallPlan plan = systemVCallPlan(
                            parameterTypes,
                            aggregateReturnUsesHiddenPointer(returnType));
                        outgoingStackSize = std::max(
                            outgoingStackSize, plan.stackSize);
                    } else {
                        const bool runtimeCall = !instruction.operands.empty() &&
                            !module_.findFunction(instruction.operands[0].name);
                        std::size_t stackArgumentCount = 0;
                        if (runtimeCall) {
                        stackArgumentCount = argumentCount > 6
                            ? argumentCount - 6 : 0;
                        } else {
                        std::vector<bool> floatingPointArguments;
                        floatingPointArguments.reserve(argumentCount);
                        for (std::size_t argumentIndex = 0;
                             argumentIndex < argumentCount;
                             ++argumentIndex) {
                            floatingPointArguments.push_back(
                                callArgumentIsNumber(instruction, argumentIndex));
                        }
                        const auto locations =
                            systemVArgumentLocations(floatingPointArguments);
                        stackArgumentCount = static_cast<std::size_t>(
                            std::count_if(
                                locations.begin(), locations.end(),
                                [](const auto& location) {
                                    return location.onStack;
                                }));
                        }
                        if (stackArgumentCount >
                            (static_cast<std::size_t>(
                                 std::numeric_limits<std::int32_t>::max()) - 15) /
                                sizeof(std::uint64_t)) {
                            throw std::runtime_error(
                                "native backend: System V outgoing argument area is too large");
                        }
                        outgoingStackSize = std::max(
                            outgoingStackSize,
                            alignTo(stackArgumentCount * sizeof(std::uint64_t), 16));
                    }
                }
                if (instruction.opcode() == Opcode::Array) {
                    const std::size_t payloadOffset = windowsAbi_ ? 32 : 0;
                    if (instruction.operands.size() >
                        (static_cast<std::size_t>(
                             std::numeric_limits<std::int32_t>::max()) - payloadOffset) /
                            sizeof(std::uint64_t)) {
                        throw std::runtime_error(
                            "native backend: array literal is too large");
                    }
                    outgoingStackSize = std::max(
                        outgoingStackSize,
                        payloadOffset +
                            instruction.operands.size() * sizeof(std::uint64_t));
                }
            }
        }
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::TryPush &&
                    instruction.operands.size() == 2) {
                    const std::string& label = instruction.operands[0].name;
                    const std::string& binding = instruction.operands[1].name;
                    errorBindings_.insert(binding);
                    valueTypes_[binding] = "Error";
                    stringSlots_.insert(binding);
                    allocateSlot(binding);
                    HandlerSite handler;
                    handler.label = label;
                    handler.binding = binding;
                    handler.previousHandlerSlot =
                        "__zp_previous_handler_" + label;
                    handler.caughtExceptionSlot =
                        "__zp_caught_exception_" + label;
                    handler.scopeDepth = instruction.handlerScopeDepth;
                    allocateSlot(handler.previousHandlerSlot);
                    allocateSlot(handler.caughtExceptionSlot);
                    valueTypes_[handler.caughtExceptionSlot] = "string";
                    stringSlots_.insert(handler.caughtExceptionSlot);
                    handlerSites_.insert_or_assign(label, std::move(handler));
                }
            }
        }
        std::size_t instructionCount = 0;
        for (const auto& block : function.blocks) {
            instructionCount += block.instructions.size();
        }
        for (std::size_t pass = 0; pass <= instructionCount; ++pass) {
            bool inferred = false;
            for (const auto& block : function.blocks) {
                for (const auto& instruction : block.instructions) {
                    if (instruction.opcode() == Opcode::Array && !instruction.result.empty() &&
                        !instruction.operands.empty()) {
                        std::string elementType;
                        bool compatible = true;
                        for (const auto& operand : instruction.operands) {
                            const std::string type = inferredType(operand);
                            if (type.empty()) {
                                compatible = false;
                                break;
                            }
                            if (elementType.empty()) elementType = type;
                            else if (elementType != type) {
                                compatible = false;
                                break;
                            }
                        }
                        if (compatible && !elementType.empty()) {
                            inferred |= setInferredType(
                                instruction.result, elementType + "[]");
                        }
                    } else if (!instruction.result.empty() &&
                               (instruction.opcode() == Opcode::Add ||
                                instruction.opcode() == Opcode::Sub ||
                                instruction.opcode() == Opcode::Mul ||
                                instruction.opcode() == Opcode::Div ||
                                instruction.opcode() == Opcode::Mod ||
                                instruction.opcode() == Opcode::BitAnd ||
                                instruction.opcode() == Opcode::BitOr ||
                                instruction.opcode() == Opcode::BitXor ||
                                instruction.opcode() == Opcode::ShiftLeft ||
                                instruction.opcode() == Opcode::ShiftRight) &&
                               instruction.operands.size() == 2 &&
                               !isStringValue(instruction.operands[0]) &&
                               !isStringValue(instruction.operands[1]) &&
                               isNumeric(instruction.operands[0]) &&
                               isNumeric(instruction.operands[1])) {
                        inferred |= setInferredType(instruction.result, "number");
                    } else if (!instruction.result.empty() &&
                               (instruction.opcode() == Opcode::Neg ||
                                instruction.opcode() == Opcode::Pos ||
                                instruction.opcode() == Opcode::BitNot ||
                                instruction.opcode() == Opcode::PreInc ||
                                instruction.opcode() == Opcode::PostInc ||
                                instruction.opcode() == Opcode::PreDec ||
                                instruction.opcode() == Opcode::PostDec ||
                                instruction.opcode() == Opcode::Dec ||
                                zplus::ir::isCompoundAssignmentOpcode(instruction.opcode())) &&
                               !instruction.operands.empty() &&
                               (zplus::ir::isCompoundAssignmentOpcode(instruction.opcode())
                                    ? isNumeric(instruction.operands[0])
                                    : isNumeric(instruction.operands[0]))) {
                        inferred |= setInferredType(instruction.result, "number");
                    } else if (!instruction.result.empty() &&
                               zplus::ir::isComparisonOpcode(instruction.opcode())) {
                        inferred |= setInferredType(instruction.result, "bool");
                    } else if (instruction.opcode() == Opcode::Index &&
                               instruction.operands.size() == 2) {
                        inferred |= setInferredType(
                            instruction.result,
                            arrayElementType(inferredType(instruction.operands[0])));
                    } else if ((instruction.opcode() == Opcode::Move ||
                                instruction.opcode() == Opcode::Load) &&
                               !instruction.result.empty() &&
                               !instruction.operands.empty()) {
                        inferred |= setInferredType(
                            instruction.result, inferredType(instruction.operands[0]));
                    } else if (instruction.opcode() == Opcode::Add &&
                               !instruction.result.empty() &&
                               instruction.operands.size() == 2 &&
                               (isStringValue(instruction.operands[0]) ||
                                isStringValue(instruction.operands[1]))) {
                        inferred |= setInferredType(instruction.result, "string");
                    } else if (instruction.opcode() == Opcode::Select &&
                               instruction.operands.size() == 3) {
                        const std::string trueType = inferredType(instruction.operands[1]);
                        if (trueType == inferredType(instruction.operands[2])) {
                            inferred |= setInferredType(instruction.result, trueType);
                        }
                    } else if (instruction.opcode() == Opcode::StructNew &&
                               !instruction.operands.empty()) {
                        inferred |= setInferredType(
                            instruction.result, instruction.operands[0].name);
                    } else if (instruction.opcode() == Opcode::Member &&
                               instruction.operands.size() == 2) {
                        if (errorBindings_.contains(
                                instruction.operands[0].name) &&
                            instruction.operands[1].name == "message") {
                            inferred |= setInferredType(instruction.result, "string");
                        } else if (const zplus::ir::StructType* structure =
                                       module_.findStructType(
                                           inferredType(instruction.operands[0]))) {
                            const auto field = std::find_if(
                                structure->fields.begin(), structure->fields.end(),
                                [&instruction](const auto& candidate) {
                                    return candidate.name == instruction.operands[1].name;
                                });
                            if (field != structure->fields.end()) {
                                inferred |= setInferredType(
                                    instruction.result,
                                    zplus::semantic::typeName(field->type));
                            }
                        }
                    } else if (instruction.opcode() == Opcode::Store &&
                               instruction.operands.size() == 2) {
                        const std::string& target = instruction.operands[0].name;
                        const std::string type = inferredType(instruction.operands[1]);
                        if (dynamicValues_.contains(target)) {
                            continue;
                        } else if (globalOffsets_.contains(target)) {
                            auto& current = globalTypes_[target];
                            if (!type.empty() && current != type) {
                                current = type;
                                inferred = true;
                            }
                        } else {
                            inferred |= setInferredType(target, type);
                        }
                    } else if (instruction.opcode() == Opcode::Call &&
                               !instruction.result.empty() &&
                               !instruction.operands.empty()) {
                        if (const Function* target =
                                module_.findFunction(instruction.operands[0].name)) {
                            inferred |= setInferredType(
                                instruction.result,
                                zplus::semantic::typeName(target->returnType));
                        } else if (instruction.resultType.kind !=
                                   zplus::semantic::TypeKind::Unknown) {
                            inferred |= setInferredType(
                                instruction.result,
                                zplus::semantic::typeName(instruction.resultType));
                        } else if (const auto* builtin = module_.builtinRegistry.find(
                                       instruction.operands[0].name);
                                   builtin && builtin->signature.returnType &&
                                   builtin->signature.returnType->kind !=
                                       zplus::semantic::TypeKind::TypeParameter) {
                            inferred |= setInferredType(
                                instruction.result,
                                zplus::semantic::typeName(
                                    *builtin->signature.returnType));
                        }
                    }
                }
            }
            if (!inferred) break;
        }
        for (const auto& [name, type] : valueTypes_) {
            if (type == "string" || type == "char" || type == "character") {
                stringSlots_.insert(name);
            }
        }
        for (const auto& [name, type] : globalTypes_) {
            if (type == "string" || type == "char" || type == "character") {
                stringSlots_.insert(name);
            }
        }
        zplus::ir::FunctionLiveness liveness =
            zplus::ir::analyzeLiveness(function);
        allocateTemporaryRegisters(function, liveness);
        allocateNamedNumericRegisters(function, liveness);
        allocateTemporaryStackSlots(function, liveness);
        if (preparedLiveness) {
            *preparedLiveness = std::move(liveness);
        }
        for (const BasicBlock& block : function.blocks) {
            for (const Instruction& instruction : block.instructions) {
                if (!instruction.result.empty() &&
                    !xmmRegisters_.contains(instruction.result)) {
                    allocateSlot(instruction.result);
                }
            }
        }
        bool hasDynamicFunctionCall = false;
        std::size_t maximumClosureCaptures = 0;
        for (const auto& block : function.blocks) {
            for (const Instruction& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::ClosureCreate) {
                    maximumClosureCaptures = std::max(
                        maximumClosureCaptures,
                        instruction.operands.size() > 0
                            ? instruction.operands.size() - 1
                            : 0);
                }
                if (instruction.opcode() == Opcode::Call &&
                    !instruction.operands.empty() && hasLambdaFunction &&
                    !module_.findFunction(instruction.operands.front().name)) {
                    hasDynamicFunctionCall = true;
                }
            }
        }
        if (hasDynamicFunctionCall) {
            allocateSlot(kFunctionValueSlot);
            allocateSlot(kFunctionIndexSlot);
            valueTypes_[kFunctionValueSlot] = "function";
            valueTypes_[kFunctionIndexSlot] = "unknown";
            maximumClosureCaptures =
                std::max(maximumClosureCaptures, maximumLambdaCaptures);
        }
        for (std::size_t index = maximumClosureCaptures; index-- > 0;) {
            const std::string scratchName =
                std::string(kClosureCaptureScratchPrefix) +
                std::to_string(index);
            allocateSlot(scratchName);
            valueTypes_[scratchName] = "unknown";
        }
        const bool usesRemainder = std::any_of(
            function.blocks.begin(), function.blocks.end(),
            [](const BasicBlock& block) {
                return std::any_of(
                    block.instructions.begin(), block.instructions.end(),
                    [](const Instruction& instruction) {
                        return instruction.opcode() == Opcode::Mod ||
                            instruction.opcode() == Opcode::ModAssign;
                    });
            });
        if (usesRemainder) {
            allocateSlot(kRemainderLeftSlot);
            allocateSlot(kRemainderRightSlot);
        }
        if (usesManagedMemory_) {
            allocateSlot(kManagedReturnValueSlot);
        }
        allocateSlot(kActiveHandlerSlot);
        allocateSlot(kCleanupOriginalSlot);
        allocateSlot(kCleanupFirstSlot);
        valueTypes_[kCleanupOriginalSlot] = "string";
        valueTypes_[kCleanupFirstSlot] = "string";
        stringSlots_.insert(kCleanupOriginalSlot);
        stringSlots_.insert(kCleanupFirstSlot);
        std::size_t deferSequence = 0;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.opcode() != Opcode::DeferPush) continue;
                if (instruction.siteId.empty() || instruction.scopeId.empty() ||
                    instruction.operands.empty()) {
                    throw std::runtime_error(
                        "native backend: malformed deferred call metadata");
                }
                const auto scope = scopeDepths_.find(instruction.scopeId);
                if (scope == scopeDepths_.end()) {
                    throw std::runtime_error(
                        "native backend: deferred call refers to an unknown scope");
                }
                DeferredSite site;
                site.id = instruction.siteId;
                site.scopeId = instruction.scopeId;
                site.callee = instruction.operands.front().name;
                site.scopeDepth = scope->second;
                site.sequence = deferSequence++;
                site.flagSlot = "__zp_defer_flag_" + site.id;
                allocateSlot(site.flagSlot);
                site.arguments.assign(
                    instruction.operands.begin() + 1,
                    instruction.operands.end());
                for (std::size_t i = 0; i < site.arguments.size(); ++i) {
                    const std::string argumentSlot =
                        "__zp_defer_arg_" + site.id + "_" + std::to_string(i);
                    allocateSlot(argumentSlot);
                    const std::string type = inferredType(site.arguments[i]);
                    if (!type.empty()) {
                        valueTypes_[argumentSlot] = type;
                    }
                    if (type == "string" || type == "char" ||
                        type == "character") {
                        stringSlots_.insert(argumentSlot);
                    }
                    site.argumentSlots.push_back(argumentSlot);
                }
                deferredSiteIndices_[site.id] = deferredSites_.size();
                deferredByScope_[site.scopeId].push_back(site.id);
                deferredSites_.push_back(std::move(site));
            }
        }
        buildManagedRootAliases(function);
        finalizeNativeAggregateStorage();
        for (const auto& [name, aggregate] : aggregateStorage_) {
            if (aggregateHasManagedFields(aggregate.type)) {
                throw std::runtime_error(
                    "native backend: precise GC roots for managed fields "
                    "inside native-layout aggregate '" + name +
                    "' are unsupported");
            }
        }
        rootMaskLength_ = windowsAbi_ ? slots_.size() : 0;
        if (windowsAbi_) {
            const std::size_t slotBytes =
                slots_.size() * sizeof(std::uint64_t);
            for (const auto& [name, displacement] : slots_) {
                const bool alwaysRoot = isAlwaysManagedRootSlot(name);
                const std::uint8_t deferredRootKind =
                    deferredManagedRootKind(name);
                const auto type = valueTypes_.find(name);
                const std::uint8_t rootKind = alwaysRoot
                    ? 1
                    : deferredRootKind != 0
                        ? deferredRootKind
                        : type == valueTypes_.end() ||
                                  type->second.empty() ||
                                  type->second == "unknown"
                            ? 0
                            : managedRootKindName(type->second);
                if (rootKind == 0 &&
                    !isManagedRootSlot(name)) {
                    continue;
                }
                const std::int64_t indexBytes =
                    static_cast<std::int64_t>(slotBytes) + displacement;
                if (indexBytes < 0 ||
                    indexBytes % sizeof(std::uint64_t) != 0) {
                    throw std::runtime_error(
                        "native backend: invalid managed root slot layout");
                }
                const std::size_t maskIndex = static_cast<std::size_t>(
                    indexBytes / sizeof(std::uint64_t));
                if (maskIndex >= rootMaskLength_) {
                    throw std::runtime_error(
                        "native backend: managed root slot is out of range");
                }
                managedRootSlots_.push_back({
                    name, displacement, maskIndex, rootKind, alwaysRoot,
                    deferredRootKind != 0});
            }
        }
        const std::size_t rootMaskStorage = windowsAbi_
            ? alignTo(rootMaskLength_, sizeof(std::uint64_t))
            : 0;
        if (rootMaskStorage > static_cast<std::size_t>(
                std::numeric_limits<std::int32_t>::max()) ||
            static_cast<std::size_t>(stackSize_) >
                static_cast<std::size_t>(
                    std::numeric_limits<std::int32_t>::max()) -
                    rootMaskStorage) {
            throw std::runtime_error(
                "native backend: managed root map is too large");
        }
        stackSize_ += static_cast<std::int32_t>(rootMaskStorage);
        rootMaskDisplacement_ = -stackSize_;
        currentRootMask_.assign(rootMaskLength_, 0);
        const std::size_t frameSize =
            static_cast<std::size_t>(stackSize_) + outgoingStackSize;
        if (frameSize > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max() - 15)) {
            throw std::runtime_error("native backend: function stack frame is too large");
        }
        stackSize_ = static_cast<std::int32_t>(alignTo(frameSize, 16));
    }

    void identifyManagedMemoryUse() {
        const bool hasLambdaFunction = std::any_of(
            module_.functions.begin(), module_.functions.end(),
            [](const Function& function) {
                return function.name.starts_with("__zp_lambda_");
            });
        const auto hasUnresolvedType = [](const auto& self, const Type& type) {
            if (type.kind == TypeKind::Unknown ||
                type.kind == TypeKind::TypeParameter) {
                return true;
            }
            if ((type.kind == TypeKind::Pointer ||
                 type.kind == TypeKind::Optional ||
                 (type.kind == TypeKind::Array &&
                  type.fixedArrayLength.has_value())) &&
                type.elementType) {
                return self(self, *type.elementType);
            }
            return false;
        };
        const auto typeNeedsRoots = [this, &hasUnresolvedType](
            const Type& type
        ) {
            if (hasUnresolvedType(hasUnresolvedType, type)) return false;
            if (type.kind == TypeKind::Optional && type.elementType) {
                return managedReferenceKind(*type.elementType) != 0 ||
                    aggregateHasManagedFields(*type.elementType);
            }
            return managedReferenceKind(type) != 0 ||
                aggregateHasManagedFields(type);
        };
        for (std::size_t pass = 0; pass <= module_.functions.size(); ++pass) {
            const auto previousGlobalTypes = globalTypes_;
            for (const auto& function : module_.functions) {
                prepareFunction(function);
                if (windowsAbi_ &&
                    (typeNeedsRoots(function.returnType) ||
                    std::any_of(
                        function.parameters.begin(),
                        function.parameters.end(),
                        [&typeNeedsRoots](const Parameter& parameter) {
                            return typeNeedsRoots(parameter.type);
                        }))) {
                    usesManagedMemory_ = true;
                }
                if (windowsAbi_) {
                    for (const BasicBlock& block : function.blocks) {
                        for (const Instruction& instruction : block.instructions) {
                            bool needsRoots = instruction.hasResult() &&
                                typeNeedsRoots(instruction.resultType);
                            for (std::size_t index = 0;
                                 !needsRoots &&
                                 index < instruction.operands.size();
                                 ++index) {
                                if (instruction.opcode() == Opcode::Call &&
                                    index == 0 &&
                                    !instruction.operands[index].name
                                         .starts_with("__zplus_binding$")) {
                                    continue;
                                }
                                needsRoots = typeNeedsRoots(
                                    instruction.operands[index].type);
                            }
                            if (needsRoots) {
                                usesManagedMemory_ = true;
                            }
                        }
                    }
                }
            }
            if (previousGlobalTypes == globalTypes_) break;
        }
        for (const auto& function : module_.functions) {
            prepareFunction(function);
            for (const auto& block : function.blocks) {
                for (const auto& instruction : block.instructions) {
                    if (instruction.opcode() == Opcode::StructNew ||
                        instruction.opcode() == Opcode::Member ||
                        instruction.opcode() == Opcode::MemberStore ||
                        instruction.opcode() == Opcode::Is) {
                        usesManagedMemory_ = true;
                        if (windowsAbi_) {
                            usesZGraphicsRuntime_ = true;
                        } else {
                            usesInputRuntime_ = true;
                        }
                    }
                    if (instruction.opcode() == Opcode::Array ||
                        instruction.opcode() == Opcode::Index ||
                        instruction.opcode() == Opcode::IndexStore) {
                        usesManagedMemory_ = true;
                    }
                    if (instruction.opcode() == Opcode::ClosureCreate) {
                        usesManagedMemory_ = true;
                        if (windowsAbi_) {
                            usesZGraphicsRuntime_ = true;
                        } else {
                            usesInputRuntime_ = true;
                        }
                    }
                    if (instruction.opcode() == Opcode::Call &&
                        !instruction.operands.empty()) {
                        const std::string& callee = instruction.operands[0].name;
                        if (hasLambdaFunction &&
                            !module_.findFunction(callee)) {
                            usesManagedMemory_ = true;
                            if (windowsAbi_) {
                                usesZGraphicsRuntime_ = true;
                            } else {
                                usesInputRuntime_ = true;
                            }
                        }
                        if ((callee == "say" || callee == "printz" || callee == "printm") &&
                            std::any_of(
                                instruction.operands.begin() + 1,
                                instruction.operands.end(),
                                [this](const Value& value) {
                                    return isNumeric(value) || isInteger(value);
                                })) {
                            usesManagedMemory_ = true;
                            if (windowsAbi_) {
                                usesZGraphicsRuntime_ = true;
                            } else {
                                usesInputRuntime_ = true;
                            }
                        }
                        if (callee.rfind("__zmemory_", 0) == 0 ||
                            callee.rfind("__zstdlib_", 0) == 0 ||
                            callee.rfind("__zjson_", 0) == 0 ||
                            callee.rfind("__zhttp_", 0) == 0 ||
                            callee.rfind("__zweb_", 0) == 0 ||
                            callee.rfind("__zsqlite_", 0) == 0 ||
                            callee.rfind("__zdata_", 0) == 0 ||
                            callee == "__zplus_stringConcat" ||
                            callee == "push" || callee == "pop" ||
                            callee == "clear" || callee == "insert" ||
                            callee == "remove" || callee == "contains" ||
                            callee == "to_string" ||
                            (callee == "length" && !module_.findFunction(callee)) ||
                            callee == "__zgraphics_numberText" ||
                            callee == "__zgraphics_eventText") {
                            usesManagedMemory_ = true;
                        }
                        if (callee == "read" || callee == "read_number" ||
                            callee == "read_integer" || callee == "read_boolean") {
                            usesInputRuntime_ = true;
                        }
                        if (callee == "read" &&
                            instruction.resultType.kind ==
                                zplus::semantic::TypeKind::String) {
                            usesManagedMemory_ = true;
                            if (windowsAbi_) usesZGraphicsRuntime_ = true;
                        }
                    }
                    if (zplus::ir::isComparisonOpcode(instruction.opcode()) &&
                        instruction.operands.size() >= 2 &&
                        (isStringValue(instruction.operands[0]) ||
                         isStringValue(instruction.operands[1]))) {
                        usesManagedMemory_ = true;
                    }
                    if (instruction.opcode() == Opcode::Add &&
                        instruction.operands.size() >= 2 &&
                        (isStringValue(instruction.operands[0]) ||
                         isStringValue(instruction.operands[1]))) {
                        usesManagedMemory_ = true;
                    }
                }
            }
        }
    }

    void buildManagedRootAliases(const Function& function) {
        std::size_t maximumPasses = 1;
        for (const BasicBlock& block : function.blocks) {
            maximumPasses += block.instructions.size();
        }
        for (std::size_t pass = 0;
             pass < maximumPasses;
             ++pass) {
            bool changed = false;
            const auto addAliases = [this, &changed](
                const std::string& destination,
                const std::string& source
            ) {
                if (destination.empty() || source.empty()) return;
                const auto found = rootAliasTargets_.find(source);
                if (found == rootAliasTargets_.end()) return;
                const auto sourceTargets = found->second;
                auto& targets = rootAliasTargets_[destination];
                for (const std::string& target : sourceTargets) {
                    changed |= targets.insert(target).second;
                }
            };
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    if (instruction.opcode() == Opcode::AddressOf &&
                        !instruction.result.empty() &&
                        !instruction.operands.empty() &&
                        instruction.operands.front().kind ==
                            Value::Kind::Identifier) {
                        const std::string& target =
                            instruction.operands.front().name;
                        changed |= rootAliasTargets_[instruction.result]
                            .insert(target).second;
                        addAliases(instruction.result, target);
                    } else if (instruction.opcode() == Opcode::Move &&
                               !instruction.result.empty() &&
                               !instruction.operands.empty()) {
                        addAliases(
                            instruction.result,
                            instruction.operands.front().name);
                    } else if (instruction.opcode() == Opcode::PointerCast &&
                               !instruction.result.empty() &&
                               !instruction.operands.empty()) {
                        addAliases(
                            instruction.result,
                            instruction.operands.front().name);
                    } else if ((instruction.opcode() == Opcode::Add ||
                                instruction.opcode() == Opcode::Sub) &&
                               !instruction.result.empty()) {
                        for (const Value& operand : instruction.operands) {
                            if (operand.type.kind == TypeKind::Pointer) {
                                addAliases(
                                    instruction.result, operand.name);
                            }
                        }
                    } else if (instruction.opcode() == Opcode::Load &&
                               !instruction.result.empty() &&
                               !instruction.operands.empty()) {
                        const auto pointerTargets = rootAliasTargets_.find(
                            instruction.operands.front().name);
                        if (pointerTargets != rootAliasTargets_.end()) {
                            const auto targets = pointerTargets->second;
                            for (const std::string& target :
                                 targets) {
                                addAliases(instruction.result, target);
                            }
                        }
                    } else if (instruction.opcode() == Opcode::Store &&
                               instruction.operands.size() == 2) {
                        addAliases(
                            instruction.operands.front().name,
                            instruction.operands.back().name);
                    } else if (instruction.opcode() ==
                                   Opcode::StoreIndirect &&
                               instruction.operands.size() == 2) {
                        const auto destinations = rootAliasTargets_.find(
                            instruction.operands.front().name);
                        if (destinations != rootAliasTargets_.end()) {
                            const auto targetSlots = destinations->second;
                            for (const std::string& destination :
                                 targetSlots) {
                                addAliases(
                                    destination,
                                    instruction.operands.back().name);
                            }
                        }
                    } else if (instruction.opcode() == Opcode::StructNew ||
                               instruction.opcode() == Opcode::Array ||
                               instruction.opcode() == Opcode::ClosureCreate) {
                        const std::size_t firstValue =
                            instruction.opcode() == Opcode::StructNew ? 1 : 0;
                        for (std::size_t index = firstValue;
                             index < instruction.operands.size();
                             ++index) {
                            if (instruction.operands[index].type.kind ==
                                TypeKind::Pointer) {
                                addAliases(
                                    instruction.result,
                                    instruction.operands[index].name);
                            }
                        }
                    } else if (instruction.opcode() == Opcode::MemberStore &&
                               instruction.operands.size() == 3 &&
                               instruction.operands[2].type.kind ==
                                   TypeKind::Pointer) {
                        addAliases(
                            instruction.operands[0].name,
                            instruction.operands[2].name);
                    } else if (instruction.opcode() == Opcode::IndexStore &&
                               instruction.operands.size() == 3 &&
                               instruction.operands[2].type.kind ==
                                   TypeKind::Pointer) {
                        addAliases(
                            instruction.operands[0].name,
                            instruction.operands[2].name);
                    } else if ((instruction.opcode() == Opcode::Member ||
                                instruction.opcode() == Opcode::Index) &&
                               !instruction.result.empty() &&
                               instruction.resultType.kind ==
                                   TypeKind::Pointer &&
                               !instruction.operands.empty()) {
                        addAliases(
                            instruction.result,
                            instruction.operands[0].name);
                    }
                }
            }
            if (!changed) break;
        }
        for (const auto& [pointer, targets] : rootAliasTargets_) {
            for (const std::string& target : targets) {
                rootAliasSources_[target].push_back(pointer);
            }
        }
    }

    bool isManagedTypeName(const std::string& type) const {
        if (type == "string" || type == "Error" || type == "function" ||
            type.starts_with("fn(") || type.ends_with("[]") ||
            (type.size() >= 2 && type.front() == '(' &&
             type.back() == ')') || type.starts_with("class:")) {
            return true;
        }
        if (const auto* structure = module_.findStructType(type)) {
            return !structure->nativeLayout;
        }
        const std::size_t genericStart = type.find('<');
        const std::string base = type.substr(0, genericStart);
        if (const auto* structure = module_.findStructType(base)) {
            return !structure->nativeLayout;
        }
        return std::find(
            module_.types.begin(), module_.types.end(),
            "class:" + base) != module_.types.end();
    }

    bool aggregateHasManagedFields(const Type& type) const {
        std::unordered_set<std::string> visiting;
        return aggregateHasManagedFields(type, visiting);
    }

    bool aggregateHasManagedFields(
        const Type& type,
        std::unordered_set<std::string>& visiting
    ) const {
        if (type.kind == TypeKind::Array) {
            return type.fixedArrayLength && type.elementType &&
                aggregateHasManagedFields(*type.elementType, visiting);
        }
        if (type.kind != TypeKind::Custom) return false;
        const zplus::ir::StructType* structure =
            module_.findStructType(zplus::semantic::typeName(type));
        if (!structure) structure = module_.findStructType(type.name);
        if (!structure || !structure->nativeLayout) return false;
        const std::string typeId = zplus::semantic::typeName(type);
        if (!visiting.insert(typeId).second) return false;
        const bool containsManagedFields = std::any_of(
            structure->fields.begin(), structure->fields.end(),
            [this, &visiting](const zplus::ir::StructField& field) {
                if (field.type.kind == TypeKind::Pointer &&
                    field.type.elementType &&
                    field.type.elementType->kind == TypeKind::Custom) {
                    const zplus::ir::StructType* pointee =
                        module_.findStructType(zplus::semantic::typeName(
                            *field.type.elementType));
                    if (!pointee) {
                        pointee = module_.findStructType(
                            field.type.elementType->name);
                    }
                    if (pointee && pointee->nativeLayout) {
                        return aggregateHasManagedFields(
                            *field.type.elementType, visiting);
                    }
                }
                return managedReferenceKind(field.type) != 0 ||
                    aggregateHasManagedFields(field.type, visiting);
            });
        visiting.erase(typeId);
        return containsManagedFields;
    }

    std::uint8_t managedReferenceKind(const Type& type) const {
        if (type.kind == TypeKind::Pointer) {
            if (!type.elementType) return 0;
            const std::uint8_t pointeeKind =
                managedReferenceKind(*type.elementType);
            if (pointeeKind == std::numeric_limits<std::uint8_t>::max()) {
                throw std::runtime_error(
                    "native backend: managed pointer indirection is too deep "
                    "for precise GC");
            }
            return pointeeKind == 0
                ? 0
                : static_cast<std::uint8_t>(pointeeKind + 1);
        }
        if (type.kind == TypeKind::Optional) {
            if (type.elementType &&
                managedReferenceKind(*type.elementType) != 0) {
                throw std::runtime_error(
                    "native backend: optional managed references are not "
                    "supported by precise GC");
            }
            return 0;
        }
        return isManagedReferenceType(type) ? 1 : 0;
    }

    std::uint8_t managedRootKindName(std::string type) const {
        if (type.empty() || type == "unknown") {
            throw std::runtime_error(
                "native backend: precise GC cannot classify a value with "
                "unknown type");
        }
        if (type.ends_with('?')) {
            return 0;
        }
        std::size_t indirections = 0;
        while (type.ends_with('*')) {
            type.pop_back();
            ++indirections;
        }
        if (indirections != 0) {
            if (isOptionalManagedRootName(type)) {
                throw std::runtime_error(
                    "native backend: pointers to optional managed references "
                    "are unsupported by precise GC");
            }
            if (type.ends_with(']') && !type.ends_with("[]")) {
                const std::size_t bracket = type.rfind('[');
                if (bracket != std::string::npos &&
                    isManagedTypeName(type.substr(0, bracket))) {
                    throw std::runtime_error(
                        "native backend: pointers to fixed aggregates "
                        "containing managed references are unsupported by "
                        "precise GC");
                }
            }
            if (!isManagedTypeName(type)) {
                const std::size_t genericStart = type.find('<');
                const std::string base = type.substr(0, genericStart);
                const zplus::ir::StructType* structure =
                    module_.findStructType(type);
                if (!structure) structure = module_.findStructType(base);
                if (structure && structure->nativeLayout &&
                    aggregateHasManagedFields(Type::custom(base))) {
                    throw std::runtime_error(
                        "native backend: pointers to native-layout "
                        "aggregates containing managed references are "
                        "unsupported by precise GC");
                }
                return 0;
            }
            if (indirections >=
                std::numeric_limits<std::uint8_t>::max()) {
                throw std::runtime_error(
                    "native backend: managed pointer indirection is too deep "
                    "for precise GC");
            }
            return static_cast<std::uint8_t>(indirections + 1);
        }
        if (type.ends_with(']') && !type.ends_with("[]")) {
            const std::size_t bracket = type.rfind('[');
            if (bracket != std::string::npos &&
                isManagedTypeName(type.substr(0, bracket))) {
                throw std::runtime_error(
                    "native backend: fixed-size aggregates containing "
                    "managed references are not supported by precise GC");
            }
            return 0;
        }
        const std::size_t genericStart = type.find('<');
        const std::string base = type.substr(0, genericStart);
        const zplus::ir::StructType* structure =
            module_.findStructType(type);
        if (!structure) structure = module_.findStructType(base);
        if (structure && structure->nativeLayout &&
            aggregateHasManagedFields(Type::custom(base))) {
            throw std::runtime_error(
                "native backend: native-layout aggregates containing "
                "managed references are not supported by precise GC");
        }
        return isManagedTypeName(type) ? 1 : 0;
    }

    bool isOptionalManagedRootName(const std::string& type) const {
        return type.ends_with('?') &&
            managedRootKindName(type.substr(0, type.size() - 1)) != 0;
    }

    bool isManagedReferenceType(const Type& type) const {
        switch (type.kind) {
            case TypeKind::String:
            case TypeKind::Function:
            case TypeKind::Tuple:
                return true;
            case TypeKind::Array:
                if (!type.fixedArrayLength) return true;
                if (type.elementType &&
                    (managedReferenceKind(*type.elementType) != 0 ||
                     aggregateHasManagedFields(*type.elementType))) {
                    throw std::runtime_error(
                        "native backend: fixed-size aggregates containing "
                        "managed references are not supported by precise GC");
                }
                return false;
            case TypeKind::Custom: {
                const std::string name =
                    zplus::semantic::typeName(type);
                if (name == "Error" || type.name == "Error") {
                    return true;
                }
                if (isEnumTypeName(name) || isEnumTypeName(type.name)) {
                    return false;
                }
                const zplus::ir::StructType* structure =
                    module_.findStructType(name);
                if (!structure) structure = module_.findStructType(type.name);
                if (structure) {
                    if (!structure->nativeLayout) return true;
                    if (aggregateHasManagedFields(type)) {
                        throw std::runtime_error(
                            "native backend: native-layout aggregates "
                            "containing managed references are not supported "
                            "by precise GC");
                    }
                    return false;
                }
                const std::string classType = "class:" + type.name;
                if (std::find(
                        module_.types.begin(), module_.types.end(),
                        classType) != module_.types.end()) {
                    return true;
                }
                throw std::runtime_error(
                    "native backend: cannot classify managed references for "
                    "unknown type '" +
                    zplus::semantic::typeName(type) + "'");
            }
            case TypeKind::Optional:
                if (type.elementType &&
                    (managedReferenceKind(*type.elementType) != 0 ||
                     aggregateHasManagedFields(*type.elementType))) {
                    throw std::runtime_error(
                        "native backend: optional managed references are not "
                        "supported by precise GC");
                }
                return false;
            case TypeKind::Unknown:
            case TypeKind::TypeParameter:
                throw std::runtime_error(
                    "native backend: precise GC requires a concrete value type");
            case TypeKind::Pointer:
            case TypeKind::Null:
            case TypeKind::Number:
            case TypeKind::Int:
            case TypeKind::Boolean:
            case TypeKind::Character:
            case TypeKind::Void:
            case TypeKind::I8:
            case TypeKind::I16:
            case TypeKind::I32:
            case TypeKind::I64:
            case TypeKind::U8:
            case TypeKind::U16:
            case TypeKind::U32:
            case TypeKind::U64:
            case TypeKind::ISize:
            case TypeKind::USize:
                return false;
        }
        return false;
    }

    std::uint8_t managedReferenceKindForValue(const Value& value) const {
        if (value.type.kind != TypeKind::Unknown) {
            return managedReferenceKind(value.type);
        }
        return managedRootKindName(
            inferredType(value));
    }

    std::string managedReferenceMaskForValues(
        const std::vector<Value>& values
    ) const {
        std::string mask;
        mask.reserve(values.size());
        for (const Value& value : values) {
            mask.push_back(
                static_cast<char>(managedReferenceKindForValue(value)));
        }
        return mask;
    }

    std::string managedReferenceMaskForTypes(
        const std::vector<Type>& types
    ) const {
        std::string mask;
        mask.reserve(types.size());
        for (const Type& type : types) {
            mask.push_back(
                static_cast<char>(managedReferenceKind(type)));
        }
        return mask;
    }

    std::vector<Type> instantiatedStructFieldTypes(
        const zplus::ir::StructType& structure,
        const Type& instanceType
    ) const {
        zplus::semantic::TypeSubstitution substitutions;
        for (std::size_t index = 0;
             index < structure.genericParameters.size() &&
             index < instanceType.arguments.size();
             ++index) {
            substitutions.emplace(
                structure.genericParameters[index].id,
                instanceType.arguments[index]);
        }
        std::vector<Type> fieldTypes;
        fieldTypes.reserve(structure.fields.size());
        for (const auto& field : structure.fields) {
            fieldTypes.push_back(
                substitutions.empty()
                    ? field.type
                    : zplus::semantic::substitute(
                          field.type, substitutions));
        }
        return fieldTypes;
    }

    bool isAlwaysManagedRootSlot(const std::string& name) const {
        return name == kCleanupOriginalSlot ||
            name == kCleanupFirstSlot ||
            name.starts_with("__zp_caught_exception_") ||
            errorBindings_.contains(name);
    }

    bool isManagedRootSlot(const std::string& name) const {
        if (aggregateStorage_.contains(name)) return false;
        if (isAlwaysManagedRootSlot(name)) return true;
        const auto found = valueTypes_.find(name);
        return found != valueTypes_.end() &&
            isManagedTypeName(found->second);
    }

    std::uint8_t deferredManagedRootKind(const std::string& name) const {
        if (!name.starts_with("__zp_defer_arg_")) return 0;
        const auto argumentType = valueTypes_.find(name);
        if (argumentType == valueTypes_.end() ||
            argumentType->second.empty() ||
            argumentType->second == "unknown") {
            throw std::runtime_error(
                "native backend: precise GC cannot classify deferred "
                "argument '" + name + "'");
        }
        if (isOptionalManagedRootName(argumentType->second)) {
            throw std::runtime_error(
                "native backend: deferred optional managed references are "
                "not supported by precise GC");
        }
        return managedRootKindName(argumentType->second);
    }

    bool isManagedGlobalRootSlot(const std::string& name) const {
        if (name == kPendingExceptionGlobal) return true;
        const auto found = globalTypes_.find(name);
        return found != globalTypes_.end() &&
            managedRootKindName(found->second) != 0;
    }

    bool isLegacyManagedTypeName(const std::string& type) const {
        if (type.ends_with('?')) {
            return isLegacyManagedTypeName(
                type.substr(0, type.size() - 1));
        }
        return type.empty() || type == "unknown" || type == "string" ||
            type == "char" || type == "character" || type == "function" ||
            type.ends_with("[]") ||
            (type.size() >= 2 && type.front() == '(' &&
             type.back() == ')') ||
            module_.findStructType(type) != nullptr;
    }

    bool isLegacyManagedRootSlot(const std::string& name) const {
        if (aggregateStorage_.contains(name)) return false;
        if (stringSlots_.contains(name) || name == kCleanupOriginalSlot ||
            name == kCleanupFirstSlot || name == kPendingExceptionGlobal ||
            name.starts_with("__zp_defer_arg_") ||
            name.starts_with("__zp_caught_exception_")) {
            return true;
        }
        if (const auto found = valueTypes_.find(name);
            found != valueTypes_.end()) {
            return isLegacyManagedTypeName(found->second);
        }
        if (const auto found = globalTypes_.find(name);
            found != globalTypes_.end()) {
            return isLegacyManagedTypeName(found->second);
        }
        return false;
    }

    std::string legacyManagedFrameRootMask() const {
        std::string mask(slots_.size(), '\0');
        const std::size_t slotBytes = slots_.size() * sizeof(std::uint64_t);
        for (const auto& [name, displacement] : slots_) {
            if (!isLegacyManagedRootSlot(name)) continue;
            const std::int64_t indexBytes =
                static_cast<std::int64_t>(slotBytes) + displacement;
            if (indexBytes < 0 || indexBytes % sizeof(std::uint64_t) != 0) {
                throw std::runtime_error(
                    "native backend: invalid managed root slot layout");
            }
            const std::size_t index = static_cast<std::size_t>(
                indexBytes / sizeof(std::uint64_t));
            if (index >= mask.size()) {
                throw std::runtime_error(
                    "native backend: managed root slot is out of range");
            }
            mask[index] = '\1';
        }
        return mask;
    }

    void emitManagedFrameEnter() {
        const std::size_t slotBytes = slots_.size() * sizeof(std::uint64_t);
        if (slotBytes > static_cast<std::size_t>(
                std::numeric_limits<std::int32_t>::max())) {
            throw std::runtime_error("native backend: managed root frame is too large");
        }
        if (windowsAbi_) {
            leaRbp(RCX, -static_cast<std::int32_t>(slotBytes));
            leaRbp(RDX, rootMaskDisplacement_);
            movImm(R8, slots_.size());
            emitImportCall("zpg_pushRootsMasked", "zgraphics_runtime.dll");
        } else {
            const std::size_t maskOffset =
                addString(legacyManagedFrameRootMask());
            leaRbp(RDI, -static_cast<std::int32_t>(slotBytes));
            leaRip(RSI, maskOffset);
            movImm(RDX, slots_.size());
            emitImportCall("zpi_push_roots_masked", "libzplus_input_runtime.so");
        }
    }

    void emitManagedFrameMap(
        const zplus::ir::LiveValueSet& liveValues
    ) {
        const auto isLive = [this, &liveValues](
            const std::string& name
        ) {
            if (liveValues.contains(name)) return true;
            const auto sources = rootAliasSources_.find(name);
            if (sources == rootAliasSources_.end()) return false;
            return std::any_of(
                sources->second.begin(), sources->second.end(),
                [&liveValues](const std::string& pointer) {
                    return liveValues.contains(pointer);
                });
        };
        const auto validateLiveValue = [this](
            const std::string& name
        ) {
            if (!slots_.contains(name)) return;
            if (aggregateStorage_.contains(name)) {
                const auto& aggregate = aggregateStorage_.at(name);
                if (aggregateHasManagedFields(aggregate.type)) {
                    throw std::runtime_error(
                        "native backend: precise GC roots for managed fields "
                        "inside native-layout aggregate '" + name +
                        "' are unsupported");
                }
                return;
            }
            const auto type = valueTypes_.find(name);
            if (type == valueTypes_.end() || type->second.empty() ||
                type->second == "unknown") {
                if (name != kFunctionIndexSlot &&
                    !name.starts_with(kClosureCaptureScratchPrefix)) {
                    throw std::runtime_error(
                        "native backend: cannot build a precise GC map for "
                        "live value '" + name + "' with unknown type");
                }
            } else if (isOptionalManagedRootName(type->second)) {
                throw std::runtime_error(
                    "native backend: precise GC roots for optional managed "
                    "value '" + name + "' are unsupported");
            }
        };
        for (const std::string& name : liveValues) {
            validateLiveValue(name);
        }
        for (const std::string& pointer : liveValues) {
            const auto targets = rootAliasTargets_.find(pointer);
            if (targets == rootAliasTargets_.end()) continue;
            for (const std::string& target : targets->second) {
                validateLiveValue(target);
            }
        }
        for (const ManagedRootSlot& rootSlot : managedRootSlots_) {
            const std::uint8_t root = rootSlot.alwaysRoot
                ? 1
                : rootSlot.deferredRoot
                    ? rootSlot.rootKind
                    : isLive(rootSlot.name) ? rootSlot.rootKind : 0;
            if (root == currentRootMask_[rootSlot.maskIndex]) continue;
            const std::int64_t displacement =
                static_cast<std::int64_t>(rootMaskDisplacement_) +
                static_cast<std::int64_t>(rootSlot.maskIndex);
            if (displacement < std::numeric_limits<std::int32_t>::min() ||
                displacement > std::numeric_limits<std::int32_t>::max()) {
                throw std::runtime_error(
                    "native backend: managed root map offset is out of range");
            }
            movByteImmediate(
                static_cast<std::int32_t>(displacement), root);
            currentRootMask_[rootSlot.maskIndex] = root;
        }
    }

    std::string managedGlobalRootMask() const {
        std::string mask(globalOffsets_.size(), '\0');
        for (const auto& [name, offset] : globalOffsets_) {
            if (!windowsAbi_) {
                const auto type = globalTypes_.find(name);
                const bool root = name == kPendingExceptionGlobal ||
                    type == globalTypes_.end() ||
                    isLegacyManagedTypeName(type->second);
                if (!root) continue;
                if (offset % sizeof(std::uint64_t) != 0) {
                    throw std::runtime_error(
                        "native backend: invalid managed global slot layout");
                }
                const std::size_t index =
                    offset / sizeof(std::uint64_t);
                if (index >= mask.size()) {
                    throw std::runtime_error(
                        "native backend: managed global slot is out of range");
                }
                mask[index] = '\1';
                continue;
            }
            if (name != kPendingExceptionGlobal) {
                const auto type = globalTypes_.find(name);
                if (type == globalTypes_.end() || type->second.empty() ||
                    type->second == "unknown") {
                    throw std::runtime_error(
                        "native backend: cannot build a precise GC map for "
                        "global '" + name + "' with unknown type");
                }
                if (isOptionalManagedRootName(type->second)) {
                    throw std::runtime_error(
                        "native backend: optional managed global roots are "
                        "not supported by precise GC");
                }
            }
            if (!isManagedGlobalRootSlot(name)) continue;
            if (offset % sizeof(std::uint64_t) != 0) {
                throw std::runtime_error(
                    "native backend: invalid managed global slot layout");
            }
            const std::size_t index = offset / sizeof(std::uint64_t);
            if (index >= mask.size()) {
                throw std::runtime_error(
                    "native backend: managed global slot is out of range");
            }
            const auto type = globalTypes_.find(name);
            mask[index] = static_cast<char>(
                type == globalTypes_.end()
                    ? 1
                    : managedRootKindName(type->second));
        }
        return mask;
    }

    void emitClearDeadManagedSlots(
        const zplus::ir::LiveValueSet& liveBefore,
        const zplus::ir::LiveValueSet& definitions,
        const zplus::ir::LiveValueSet& liveAfter
    ) {
        const auto isLiveAfter = [this, &liveAfter](
            const std::string& name
        ) {
            if (liveAfter.contains(name)) return true;
            if (!windowsAbi_) return false;
            const auto sources = rootAliasSources_.find(name);
            return sources != rootAliasSources_.end() &&
                std::any_of(
                    sources->second.begin(), sources->second.end(),
                    [&liveAfter](const std::string& pointer) {
                        return liveAfter.contains(pointer);
                    });
        };
        const auto clearDeadSlot = [&](
            const std::string& name, std::int32_t displacement,
            bool managedRoot
        ) {
            if (name.starts_with("__zp_") || isLiveAfter(name) ||
                (!liveBefore.contains(name) && !definitions.contains(name)) ||
                !managedRoot) {
                return;
            }
            movStoreZero(displacement);
        };
        if (windowsAbi_) {
            for (const ManagedRootSlot& rootSlot : managedRootSlots_) {
                clearDeadSlot(
                    rootSlot.name, rootSlot.displacement, true);
            }
        } else {
            for (const auto& [name, displacement] : slots_) {
                clearDeadSlot(
                    name, displacement, isLegacyManagedRootSlot(name));
            }
        }
    }

    void emitManagedFrameExit() {
        if (windowsAbi_) {
            emitImportCall("zpg_popRoots", "zgraphics_runtime.dll");
        } else {
            emitImportCall("zpi_pop_roots", "libzplus_input_runtime.so");
        }
    }

    bool mayClobberXmmTemporaries(
        const Instruction& instruction
    ) const {
        const Opcode opcode = instruction.opcode();
        if (opcode == Opcode::Call || opcode == Opcode::ScopePop ||
            opcode == Opcode::Throw || opcode == Opcode::Mod ||
            opcode == Opcode::ModAssign || opcode == Opcode::Array ||
            opcode == Opcode::Index || opcode == Opcode::IndexStore ||
            opcode == Opcode::Member || opcode == Opcode::MemberStore ||
            opcode == Opcode::MemberPointer || opcode == Opcode::StructNew ||
            opcode == Opcode::Is) {
            return true;
        }
        if ((opcode == Opcode::Add || zplus::ir::isComparisonOpcode(opcode)) &&
            std::any_of(
                instruction.operands.begin(), instruction.operands.end(),
                [this](const Value& operand) {
                    return isStringValue(operand);
                })) {
            return true;
        }
        return false;
    }

    bool mayTriggerManagedSafepoint(
        const Instruction& instruction
    ) const {
        return instruction.opcode() == Opcode::Ret ||
            instruction.opcode() == Opcode::ClosureCreate ||
            mayClobberXmmTemporaries(instruction);
    }

    bool isRegisterCandidate(const Instruction& instruction) const {
        if (!instruction.hasResult() ||
            instruction.resultType.kind != TypeKind::Number ||
            !instruction.result.starts_with('%') ||
            slots_.contains(instruction.result)) {
            return false;
        }
        const auto resultType = valueTypes_.find(instruction.result);
        if (resultType == valueTypes_.end() ||
            resultType->second != "number") {
            return false;
        }
        const Opcode opcode = instruction.opcode();
        const bool binaryNumeric =
            opcode == Opcode::Add || opcode == Opcode::Sub || opcode == Opcode::Mul ||
            opcode == Opcode::Div || opcode == Opcode::BitAnd || opcode == Opcode::BitOr ||
            opcode == Opcode::BitXor || opcode == Opcode::ShiftLeft || opcode == Opcode::ShiftRight;
        if (binaryNumeric) {
            return instruction.operands.size() == 2 &&
                isNumeric(instruction.operands[0]) &&
                isNumeric(instruction.operands[1]) &&
                !isStringValue(instruction.operands[0]) &&
                !isStringValue(instruction.operands[1]);
        }
        if (opcode == Opcode::Neg || opcode == Opcode::Pos ||
            opcode == Opcode::BitNot) {
            return instruction.operands.size() == 1 &&
                isNumeric(instruction.operands.front());
        }
        if (opcode == Opcode::Move) {
            return instruction.operands.size() == 1 &&
                isNumeric(instruction.operands.front());
        }
        return false;
    }

    void allocateTemporaryRegisters(
        const Function& function,
        const zplus::ir::FunctionLiveness& liveness
    ) {
        struct Interval {
            std::string name;
            std::size_t start = 0;
            std::size_t end = 0;
        };
        struct ActiveInterval {
            std::size_t end = 0;
            std::uint8_t reg = 0;
        };

        std::vector<Interval> intervals;
        for (std::size_t blockIndex = 0;
             blockIndex < function.blocks.size();
             ++blockIndex) {
            const BasicBlock& block = function.blocks[blockIndex];
            const auto& blockLiveness = liveness.blocks[blockIndex];
            for (std::size_t instructionIndex = 0;
                 instructionIndex < block.instructions.size();
                 ++instructionIndex) {
                const Instruction& definition =
                    block.instructions[instructionIndex];
                if (!isRegisterCandidate(definition) ||
                    blockLiveness.liveOut.contains(definition.result)) {
                    continue;
                }

                std::size_t lastUse = instructionIndex;
                bool hasUse = false;
                bool localUsesOnly = true;
                for (std::size_t otherBlock = 0;
                     otherBlock < liveness.blocks.size();
                     ++otherBlock) {
                    const auto& other = liveness.blocks[otherBlock];
                    if (otherBlock != blockIndex &&
                        (other.liveIn.contains(definition.result) ||
                         other.liveOut.contains(definition.result))) {
                        localUsesOnly = false;
                    }
                    for (std::size_t useIndex = 0;
                         useIndex < other.instructions.size();
                         ++useIndex) {
                        if (!other.instructions[useIndex].uses.contains(
                                definition.result)) {
                            continue;
                        }
                        if (otherBlock != blockIndex ||
                            useIndex < instructionIndex ||
                            mayClobberXmmTemporaries(
                                block.instructions[useIndex])) {
                            localUsesOnly = false;
                            continue;
                        }
                        hasUse = true;
                        lastUse = std::max(lastUse, useIndex);
                    }
                }
                if (!localUsesOnly || !hasUse) continue;

                for (std::size_t index = instructionIndex + 1;
                     index <= lastUse;
                     ++index) {
                    if (mayClobberXmmTemporaries(block.instructions[index])) {
                        localUsesOnly = false;
                        break;
                    }
                }
                if (localUsesOnly) {
                    intervals.push_back({
                        definition.result, instructionIndex, lastUse});
                }
            }
        }

        std::sort(
            intervals.begin(), intervals.end(),
            [](const Interval& left, const Interval& right) {
                return left.start < right.start ||
                    (left.start == right.start && left.end < right.end);
            });
        constexpr std::uint8_t registers[] = {2, 3, 4, 5};
        std::vector<ActiveInterval> active;
        std::vector<std::uint8_t> freeRegisters(
            std::begin(registers), std::end(registers));
        for (const Interval& interval : intervals) {
            for (std::size_t index = active.size(); index-- > 0;) {
                if (active[index].end < interval.start) {
                    freeRegisters.push_back(active[index].reg);
                    active.erase(active.begin() +
                                 static_cast<std::ptrdiff_t>(index));
                }
            }
            if (freeRegisters.empty()) continue;
            const std::uint8_t reg = freeRegisters.back();
            freeRegisters.pop_back();
            xmmRegisters_.insert_or_assign(interval.name, reg);
            active.push_back({interval.end, reg});
        }
    }

    void allocateNamedNumericRegisters(
        const Function& function,
        const zplus::ir::FunctionLiveness& liveness
    ) {
        (void)liveness;
        struct Interval {
            std::string name;
            std::size_t start = 0;
            std::size_t end = 0;
        };
        struct ActiveInterval {
            std::size_t end = 0;
            std::uint8_t reg = 0;
        };

        std::unordered_set<std::string> candidates;
        std::unordered_set<std::string> addressTaken;
        for (const BasicBlock& block : function.blocks) {
            for (const Instruction& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::AddressOf &&
                    !instruction.operands.empty()) {
                    addressTaken.insert(instruction.operands.front().name);
                }
                if (instruction.opcode() != Opcode::Alloc ||
                    instruction.operands.empty()) {
                    continue;
                }
                const Value& name = instruction.operands.front();
                if (isNumericName(name.name) &&
                    !globalOffsets_.contains(name.name) &&
                    !addressTaken.contains(name.name)) {
                    candidates.insert(name.name);
                }
            }
        }

        std::vector<Interval> intervals;
        for (const std::string& name : candidates) {
            std::size_t first = std::numeric_limits<std::size_t>::max();
            std::size_t last = 0;
            std::size_t position = 0;
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    bool usesName = false;
                    for (const Value& operand : instruction.operands) {
                        if (operand.name == name) {
                            usesName = true;
                            break;
                        }
                    }
                    if ((instruction.hasResult() &&
                         instruction.result == name) ||
                        (instruction.opcode() == Opcode::Store &&
                         !instruction.operands.empty() &&
                         instruction.operands.front().name == name)) {
                        usesName = true;
                    }
                    if (usesName) {
                        first = std::min(first, position);
                        last = std::max(last, position);
                    }
                    ++position;
                }
            }
            if (first == std::numeric_limits<std::size_t>::max()) {
                continue;
            }
            std::size_t scanPosition = 0;
            bool clobbered = false;
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    if (scanPosition >= first &&
                        scanPosition <= last &&
                        mayClobberXmmTemporaries(instruction)) {
                        clobbered = true;
                        break;
                    }
                    ++scanPosition;
                }
                if (clobbered) break;
            }
            if (clobbered) continue;
            intervals.push_back({name, first, last});
        }

        std::sort(
            intervals.begin(), intervals.end(),
            [](const Interval& left, const Interval& right) {
                return left.start < right.start ||
                    (left.start == right.start && left.end < right.end);
            });
        constexpr std::uint8_t systemVRegisters[] = {6, 7, 8, 9, 10, 11};
        std::vector<ActiveInterval> active;
        std::vector<std::uint8_t> freeRegisters;
        if (!windowsAbi_) {
            freeRegisters.assign(
                std::begin(systemVRegisters),
                std::end(systemVRegisters));
        }
        for (const Interval& interval : intervals) {
            for (std::size_t index = active.size(); index-- > 0;) {
                if (active[index].end < interval.start) {
                    freeRegisters.push_back(active[index].reg);
                    active.erase(active.begin() +
                                 static_cast<std::ptrdiff_t>(index));
                }
            }
            if (freeRegisters.empty()) continue;
            const std::uint8_t reg = freeRegisters.back();
            freeRegisters.pop_back();
            xmmRegisters_.insert_or_assign(interval.name, reg);
            active.push_back({interval.end, reg});
        }
    }

    void allocateTemporaryStackSlots(
        const Function& function,
        const zplus::ir::FunctionLiveness& liveness
    ) {
        if (usesManagedMemory_) return;

        struct Interval {
            std::string name;
            std::size_t start = 0;
            std::size_t end = 0;
        };
        struct ActiveInterval {
            std::size_t end = 0;
            std::size_t slot = 0;
        };
        std::unordered_map<std::string, std::size_t> colors;
        std::size_t maximumSlots = 0;

        for (std::size_t blockIndex = 0;
             blockIndex < function.blocks.size();
             ++blockIndex) {
            const BasicBlock& block = function.blocks[blockIndex];
            const auto& blockLiveness = liveness.blocks[blockIndex];
            std::vector<Interval> intervals;
            for (std::size_t instructionIndex = 0;
                 instructionIndex < block.instructions.size();
                 ++instructionIndex) {
                const Instruction& instruction =
                    block.instructions[instructionIndex];
                if (!instruction.hasResult() ||
                    !instruction.result.starts_with('%') ||
                    xmmRegisters_.contains(instruction.result) ||
                    blockLiveness.liveOut.contains(instruction.result) ||
                    (instruction.resultType.kind != TypeKind::Number &&
                     instruction.resultType.kind != TypeKind::Boolean)) {
                    continue;
                }
                const auto type = valueTypes_.find(instruction.result);
                if (type == valueTypes_.end() ||
                    (type->second != "number" && type->second != "bool")) {
                    continue;
                }
                std::size_t lastUse = instructionIndex;
                bool localUsesOnly = true;
                for (std::size_t otherBlock = 0;
                     otherBlock < liveness.blocks.size();
                     ++otherBlock) {
                    const auto& other = liveness.blocks[otherBlock];
                    if (otherBlock != blockIndex &&
                        (other.liveIn.contains(instruction.result) ||
                         other.liveOut.contains(instruction.result))) {
                        localUsesOnly = false;
                    }
                    for (std::size_t useIndex = 0;
                         useIndex < other.instructions.size();
                         ++useIndex) {
                        if (!other.instructions[useIndex].uses.contains(
                                instruction.result)) {
                            continue;
                        }
                        if (otherBlock != blockIndex ||
                            useIndex < instructionIndex) {
                            localUsesOnly = false;
                        } else {
                            lastUse = std::max(lastUse, useIndex);
                        }
                    }
                }
                if (localUsesOnly) {
                    intervals.push_back({
                        instruction.result, instructionIndex, lastUse});
                }
            }

            std::sort(
                intervals.begin(), intervals.end(),
                [](const Interval& left, const Interval& right) {
                    return left.start < right.start ||
                        (left.start == right.start && left.end < right.end);
                });
            std::vector<ActiveInterval> active;
            std::vector<std::size_t> freeSlots;
            std::size_t nextSlot = 0;
            for (const Interval& interval : intervals) {
                for (std::size_t index = active.size(); index-- > 0;) {
                    if (active[index].end < interval.start) {
                        freeSlots.push_back(active[index].slot);
                        active.erase(active.begin() +
                                     static_cast<std::ptrdiff_t>(index));
                    }
                }
                const std::size_t slotIndex = freeSlots.empty()
                    ? nextSlot++
                    : freeSlots.back();
                if (!freeSlots.empty()) freeSlots.pop_back();
                colors.insert_or_assign(interval.name, slotIndex);
                active.push_back({interval.end, slotIndex});
            }
            maximumSlots = std::max(maximumSlots, nextSlot);
        }

        std::vector<std::int32_t> displacements;
        displacements.reserve(maximumSlots);
        for (std::size_t index = 0; index < maximumSlots; ++index) {
            stackSize_ += 8;
            displacements.push_back(-stackSize_);
        }
        for (const auto& [name, color] : colors) {
            slots_.emplace(name, displacements[color]);
        }
    }

    void allocateSlot(const std::string& name) {
        if (name.empty() || slots_.contains(name)) return;
        stackSize_ += 8;
        slots_.emplace(name, -stackSize_);
    }

    bool isNativeAggregateType(const Type& type) const {
        if (type.kind != TypeKind::Custom) return false;
        const zplus::ir::StructType* structure =
            module_.findStructType(type.name);
        return structure && structure->nativeLayout;
    }

    void allocateNativeAggregateSlot(const std::string& name,
                                     const Type& type) {
        if (name.empty() || aggregateStorage_.contains(name)) return;
        if (!isNativeAggregateType(type)) return;
        const zplus::ir::MemoryLayoutCalculator layout(module_);
        const std::size_t size = layout.sizeOf(type);
        const std::size_t alignment = layout.alignOf(type);
        if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
            throw std::runtime_error(
                "native backend: aggregate stack alignment is invalid");
        }
        allocateSlot(name);
        aggregateStorage_.emplace(
            name, AggregateStackStorage{type, slots_.at(name), 0,
                                        size, alignment});
    }

    void finalizeNativeAggregateStorage() {
        std::size_t storageCursor = static_cast<std::size_t>(stackSize_);
        const std::size_t maximumFrameSize = static_cast<std::size_t>(
            std::numeric_limits<std::int32_t>::max());
        for (auto& [_, storage] : aggregateStorage_) {
            const std::size_t storageSize =
                std::max<std::size_t>(storage.size, 1);
            const std::size_t padding = storage.alignment - 1;
            if (storageSize > maximumFrameSize ||
                padding > maximumFrameSize - storageSize ||
                storageCursor > maximumFrameSize - storageSize - padding) {
                throw std::runtime_error(
                    "native backend: aggregate stack storage is too large");
            }
            storageCursor += storageSize + padding;
            storage.bufferBase = -static_cast<std::int32_t>(storageCursor);
        }
        stackSize_ = static_cast<std::int32_t>(storageCursor);
    }

    void generateFunction(const Function& function) {
        if (function.name.empty() || function.blocks.empty()) {
            throw std::runtime_error("native backend: function has no name or entry block");
        }
        if (function.isInterrupt) {
            if (!freestanding_) {
                throw std::runtime_error(
                    "native backend: interrupt handlers require the "
                    "x86_64-freestanding target");
            }
            if (!isType(function.returnType, TypeKind::Void) ||
                function.parameters.size() > 1 ||
                (!function.parameters.empty() &&
                 !isType(function.parameters.front().type, TypeKind::U64))) {
                throw std::runtime_error(
                    "native backend: interrupt handler must return void and "
                    "take zero parameters or one u64 error code");
            }
            if (function.interruptVector) {
                if (*function.interruptVector > 255) {
                    throw std::runtime_error(
                        "native backend: interrupt vector must be in the range 0 through 255");
                }
                const std::uint16_t vector = *function.interruptVector;
                const bool vectorHasErrorCode = vector == 8 || vector == 10 ||
                    vector == 11 || vector == 12 || vector == 13 || vector == 14 ||
                    vector == 17 || vector == 21 || vector == 29 || vector == 30;
                if (vectorHasErrorCode != (function.parameters.size() == 1)) {
                    throw std::runtime_error(
                        "native backend: interrupt vector and hardware error-code parameter do not match");
                }
            } else if (function.parameters.size() == 1) {
                throw std::runtime_error(
                    "native backend: interrupt error-code parameter requires an explicit vector");
            }
            const auto interruptSafeCall = [](const Instruction& instruction) {
                if (instruction.opcode() != Opcode::Call ||
                    instruction.operands.empty()) {
                    return true;
                }
                const std::string& name = instruction.operands.front().name;
                return name == "__zp_halt" || name == "__zp_cli" ||
                    name == "__zp_sti" || name == "__zp_mfence" ||
                    name == "__zp_lfence" || name == "__zp_sfence" ||
                    name == "__zp_rdtsc" || name == "__zp_invlpg" ||
                    name == "__zp_ptr_to_usize" ||
                    name == "__zp_ptr_from_usize" ||
                    name.starts_with("__zp_atomic_") ||
                    name.starts_with("__zp_volatile_") ||
                    name.starts_with("__zp_mem") ||
                    name.starts_with("__zp_port_");
            };
            const auto managedValueType = [this](const Type& type) {
                if (type.kind == TypeKind::Pointer) {
                    return type.elementType &&
                        type.elementType->kind == TypeKind::Custom &&
                        module_.findStructType(type.elementType->name) &&
                        !module_.findStructType(type.elementType->name)->nativeLayout;
                }
                if (type.kind == TypeKind::String ||
                    type.kind == TypeKind::Array ||
                    type.kind == TypeKind::Tuple ||
                    type.kind == TypeKind::Function) {
                    return true;
                }
                return type.kind == TypeKind::Custom &&
                    module_.findStructType(type.name) != nullptr;
            };
            for (const BasicBlock& block : function.blocks) {
                for (const Instruction& instruction : block.instructions) {
                    const Opcode opcode = instruction.opcode();
                    // Alloc represents a compiler-managed local slot in IR,
                    // not a heap allocation. Scalar locals are safe in an
                    // interrupt handler because they lower to stack storage.
                    if (opcode == Opcode::Array ||
                        opcode == Opcode::StructNew ||
                        opcode == Opcode::ClosureCreate ||
                        opcode == Opcode::FunctionRef || opcode == Opcode::Throw ||
                        opcode == Opcode::TryPush || opcode == Opcode::TryPop ||
                        opcode == Opcode::DeferPush || opcode == Opcode::Index ||
                        opcode == Opcode::IndexStore || opcode == Opcode::Member ||
                        opcode == Opcode::MemberPointer ||
                        opcode == Opcode::MemberStore ||
                        !interruptSafeCall(instruction) ||
                        managedValueType(instruction.resultType)) {
                        throw std::runtime_error(
                            "native backend: interrupt handlers cannot use "
                            "managed allocations, exceptions, or hosted runtime calls");
                    }
                    const std::size_t firstOperand =
                        opcode == Opcode::Call ? 1 : 0;
                    for (std::size_t index = firstOperand;
                         index < instruction.operands.size(); ++index) {
                        if (managedValueType(instruction.operands[index].type)) {
                            throw std::runtime_error(
                                "native backend: interrupt handlers cannot use "
                                "managed allocations, exceptions, or hosted runtime calls");
                        }
                    }
                }
            }
        }
        if (windowsAbi_ &&
            isType(function.returnType, TypeKind::Function) &&
            std::any_of(
                function.blocks.begin(), function.blocks.end(),
                [](const BasicBlock& block) {
                    return std::any_of(
                        block.instructions.begin(), block.instructions.end(),
                        [](const Instruction& instruction) {
                            return instruction.opcode() ==
                                Opcode::ClosureCreate;
                        });
                })) {
            throw std::runtime_error(
                "native backend: returning closures from functions is unsupported");
        }
        zplus::ir::FunctionLiveness rootLiveness;
        prepareFunction(function, &rootLiveness);
        if (function.isInterrupt) {
            allocateSlot(kInterruptSavedStackSlot);
            allocateSlot(kInterruptFxSaveSlot);
        }
        const std::size_t functionBegin = code_.size();
        functionOffsets_[function.name] = functionBegin;
        if (function.isInterrupt) {
            constexpr std::array<std::uint8_t, 15> savedRegisters{
                RAX, RCX, RDX, RBX, RBP, RSI, RDI,
                R8, R9, R10, R11, R12, R13, R14, R15};
            for (const std::uint8_t reg : savedRegisters) {
                if (reg >= R8) emit8(0x41);
                emit8(static_cast<std::uint8_t>(0x50 + (reg & 7)));
            }
            movReg(R11, RSP);
            emit8(0x48); emit8(0x83); emit8(0xE4); emit8(0xF0);
            emit8(0x48); emit8(0x81); emit8(0xEC); emit32(512);
            emit8(0x48); emit8(0x0F); emit8(0xAE);
            modrm(0, 0, RSP); // fxsave64 [rsp]
            emit8(0x24);
            movReg(R10, RSP);
            emit8(0x48); emit8(0x83); emit8(0xEC); emit8(8);
        }
        emit8(0x55);
        emit8(0x48); emit8(0x89); emit8(0xE5);
        if (stackSize_ > 0) {
            emit8(0x48); emit8(0x81); emit8(0xEC); emit32(stackSize_);
        }
        if (usesManagedMemory_ && !function.isInterrupt) {
            for (const auto& [_, displacement] : slots_) {
                movStoreZero(displacement);
            }
            for (std::size_t index = 0;
                 windowsAbi_ && index < rootMaskLength_;
                 ++index) {
                const std::int64_t displacement =
                    static_cast<std::int64_t>(rootMaskDisplacement_) +
                    static_cast<std::int64_t>(index);
                movByteImmediate(
                    static_cast<std::int32_t>(displacement), 0);
            }
        }
        for (const auto& [_, storage] : aggregateStorage_) {
            leaRbp(RAX, storage.bufferBase);
            if (storage.alignment > 1) {
                const std::uint64_t alignmentMask =
                    static_cast<std::uint64_t>(storage.alignment - 1);
                movImm(R10, alignmentMask);
                binary(0x01, RAX, R10);
                movImm(R10, ~alignmentMask);
                binary(0x21, RAX, R10);
            }
            movStore(storage.addressSlot, RAX);
        }
        if (function.isInterrupt) {
            movStore(slot(kInterruptSavedStackSlot), R11);
            movStore(slot(kInterruptFxSaveSlot), R10);
        }
        movStoreZero(slot(kActiveHandlerSlot));
        for (const DeferredSite& site : deferredSites_) {
            movStoreZero(slot(site.flagSlot));
        }
        if (function.isInterrupt && function.parameters.size() == 1) {
            movLoad(R10, slot(kInterruptSavedStackSlot));
            emit8(0x49); emit8(0x8B); modrm(2, RAX, R10); emit32(120);
            movStore(slot(function.parameters.front().name), RAX);
        } else if (!function.isInterrupt) {
        const bool hiddenReturn =
            aggregateReturnUsesHiddenPointer(function.returnType);
        if (hiddenReturn) {
            movStore(slot(kAggregateSretPointerSlot),
                     windowsAbi_ ? RCX : RDI);
        }
        std::vector<Type> parameterTypes;
        parameterTypes.reserve(function.parameters.size());
        for (const Parameter& parameter : function.parameters) {
            parameterTypes.push_back(parameter.type);
        }
        const SystemVCallPlan systemVPlan = windowsAbi_
            ? SystemVCallPlan{}
            : systemVCallPlan(parameterTypes, hiddenReturn);
        for (std::size_t i = 0; i < function.parameters.size(); ++i) {
            const Parameter& parameter = function.parameters[i];
            if (isNativeAggregateType(parameter.type)) {
                const std::size_t size =
                    zplus::ir::MemoryLayoutCalculator(module_).sizeOf(
                        parameter.type);
                const Value destination{parameter.name, Value::Kind::Identifier};
                loadValue(destination, R11);
                if (windowsAbi_) {
                    const std::size_t position = i + (hiddenReturn ? 1 : 0);
                    const bool indirect =
                        windowsAggregateIndirect(parameter.type);
                    std::uint8_t sourceRegister = RAX;
                    if (position < 4) {
                        sourceRegister = argumentRegisters()[position];
                    } else {
                        const std::size_t displacement = 48 +
                            (position - 4) * sizeof(std::uint64_t);
                        if (displacement > static_cast<std::size_t>(
                                std::numeric_limits<std::int32_t>::max())) {
                            throw std::runtime_error(
                                "native backend: function parameter area is too large");
                        }
                        movLoad(RAX, static_cast<std::int32_t>(displacement));
                    }
                    if (!indirect) {
                        storeAggregateRegister(
                            R11, 0, sourceRegister, size);
                    } else {
                        movReg(R10, sourceRegister);
                        for (std::size_t offset = 0; offset < size;) {
                            const std::size_t width =
                                aggregateChunkWidth(size - offset);
                            loadRawMemory(RAX, R10,
                                static_cast<std::int32_t>(offset), width);
                            storeRawMemory(R11,
                                static_cast<std::int32_t>(offset), RAX, width);
                            offset += width;
                        }
                    }
                } else {
                    const SystemVPlannedArgument& location =
                        systemVPlan.arguments[i];
                    if (location.onStack) {
                        const std::size_t displacement = 16 +
                            location.stackOffset;
                        if (displacement > static_cast<std::size_t>(
                                std::numeric_limits<std::int32_t>::max())) {
                            throw std::runtime_error(
                                "native backend: System V parameter area is too large");
                        }
                        leaRbp(R10, static_cast<std::int32_t>(displacement));
                        for (std::size_t offset = 0; offset < size;) {
                            const std::size_t width =
                                aggregateChunkWidth(size - offset);
                            loadRawMemory(RAX, R10,
                                static_cast<std::int32_t>(offset), width);
                            storeRawMemory(R11,
                                static_cast<std::int32_t>(offset), RAX, width);
                            offset += width;
                        }
                    } else {
                        for (const SystemVAggregatePiece& piece :
                             location.pieces) {
                            if (piece.classification ==
                                SystemVEightbyteClass::Sse) {
                                gprMoveFromXmm(RAX, piece.registerIndex);
                            } else {
                                movReg(RAX,
                                    argumentRegisters()[piece.registerIndex]);
                            }
                            storeRawMemory(R11,
                                static_cast<std::int32_t>(piece.byteOffset),
                                RAX, piece.byteSize);
                        }
                    }
                }
            } else {
                if (windowsAbi_) {
                    const std::size_t position = i + (hiddenReturn ? 1 : 0);
                    if (position < 4) {
                        if (isType(parameter.type, TypeKind::Number)) {
                            xmmStore(slot(parameter.name),
                                     static_cast<std::uint8_t>(position));
                        } else {
                            movStore(slot(parameter.name),
                                     argumentRegisters()[position]);
                        }
                    } else {
                        const std::size_t displacement = 48 +
                            (position - 4) * sizeof(std::uint64_t);
                        if (displacement > static_cast<std::size_t>(
                                std::numeric_limits<std::int32_t>::max())) {
                            throw std::runtime_error(
                                "native backend: function parameter area is too large");
                        }
                        movLoad(RAX, static_cast<std::int32_t>(displacement));
                        movStore(slot(parameter.name), RAX);
                    }
                } else {
                    const SystemVPlannedArgument& location =
                        systemVPlan.arguments[i];
                    if (location.onStack) {
                        const std::size_t displacement = 16 +
                            location.stackOffset;
                        if (displacement > static_cast<std::size_t>(
                                std::numeric_limits<std::int32_t>::max())) {
                            throw std::runtime_error(
                                "native backend: System V parameter area is too large");
                        }
                        movLoad(RAX, static_cast<std::int32_t>(displacement));
                        if (location.floatingPoint) {
                            xmmMoveFromGpr(15, RAX);
                            xmmStore(slot(parameter.name), 15);
                        } else {
                            movStore(slot(parameter.name), RAX);
                        }
                    } else if (location.floatingPoint) {
                        xmmStore(slot(parameter.name), location.registerIndex);
                    } else {
                        movStore(slot(parameter.name),
                                 argumentRegisters()[location.registerIndex]);
                    }
                }
            }
            if (zplus::semantic::isIntegerType(parameter.type.kind)) {
                movLoad(RAX, slot(parameter.name));
                normalizeIntegerRegister(parameter.type.kind, RAX);
                movStore(slot(parameter.name), RAX);
            }
        }
        }
        if (usesManagedMemory_ && !function.isInterrupt) {
            emitManagedFrameEnter();
        }

        for (std::size_t blockIndex = 0;
             blockIndex < function.blocks.size();
             ++blockIndex) {
            const auto& block = function.blocks[blockIndex];
            localLabels_[blockLabel(function.name, block.label)] = code_.size();
            if (const auto handler = handlerSites_.find(block.label);
                handler != handlerSites_.end()) {
                emitCatchEntry(handler->second, function.name);
            }
            for (std::size_t instructionIndex = 0;
                 instructionIndex < block.instructions.size();
                 ++instructionIndex) {
                if (windowsAbi_ && usesManagedMemory_ &&
                    !function.isInterrupt &&
                    mayTriggerManagedSafepoint(
                        block.instructions[instructionIndex])) {
                    emitManagedFrameMap(
                        rootLiveness.blocks[blockIndex]
                            .instructions[instructionIndex].liveBefore);
                }
                emitInstruction(block.instructions[instructionIndex], function.name);
                if (usesManagedMemory_ && !function.isInterrupt) {
                    const auto& instructionLiveness =
                        rootLiveness.blocks[blockIndex]
                            .instructions[instructionIndex];
                    emitClearDeadManagedSlots(
                        instructionLiveness.liveBefore,
                        instructionLiveness.definitions,
                        instructionLiveness.liveAfter);
                }
            }
            const Instruction* last = block.lastInstruction();
            if (!last || (last->opcode() != Opcode::Branch && last->opcode() != Opcode::ConditionalBranch &&
                          last->opcode() != Opcode::Switch && last->opcode() != Opcode::Ret)) {
                if (usesManagedMemory_ && !function.isInterrupt) {
                    emitManagedFrameExit();
                }
                if (function.isInterrupt) {
                    movLoad(R11, slot(kInterruptSavedStackSlot));
                    movLoad(R10, slot(kInterruptFxSaveSlot));
                    emit8(0x49); emit8(0x0F); emit8(0xAE);
                    modrm(0, 1, R10); // fxrstor64 [r10]
                    movReg(RSP, R11);
                    constexpr std::array<std::uint8_t, 15> savedRegisters{
                        RAX, RCX, RDX, RBX, RBP, RSI, RDI,
                        R8, R9, R10, R11, R12, R13, R14, R15};
                    for (auto index = savedRegisters.rbegin();
                         index != savedRegisters.rend(); ++index) {
                        const std::uint8_t reg = *index;
                        if (reg >= R8) emit8(0x41);
                        emit8(static_cast<std::uint8_t>(0x58 + (reg & 7)));
                    }
                    if (function.parameters.size() == 1) {
                        emit8(0x48); emit8(0x83); emit8(0xC4); emit8(8);
                    }
                    emit8(0x48); emit8(0xCF); // iretq
                } else if (isType(function.returnType, TypeKind::Number)) {
                    movImm(RAX, 0);
                    xmmMoveFromGpr(0, RAX);
                    emit8(0xC9);
                    emit8(0xC3);
                } else {
                    movImm(RAX, 0);
                    emit8(0xC9);
                    emit8(0xC3);
                }
            }
        }
        for (const auto& fixup : branchFixups_) {
            const auto found = localLabels_.find(fixup.target);
            if (found == localLabels_.end()) {
                throw std::runtime_error("native backend: unknown basic block '" + fixup.target + "'");
            }
            patchRelative(fixup.offset, found->second);
        }
        if (windowsAbi_) {
            image_.unwindFunctions.push_back({
                functionBegin,
                code_.size(),
                static_cast<std::uint32_t>(stackSize_),
                11,
                true
            });
        }
        image_.functionSymbols.push_back({
            function.name,
            functionBegin,
            code_.size() - functionBegin
        });
        branchFixups_.clear();
        localLabels_.clear();
    }

    void generateEntryStub() {
        const Function* entry = module_.findFunction("main");
        if (!entry) entry = module_.findFunction(zplus::ir::kTopLevelEntryName);
        if (!entry) entry = module_.findFunction("start");
        if (!entry) entry = &module_.functions.front();
        if (!entry->parameters.empty()) {
            throw std::runtime_error("native entry function '" + entry->name +
                                     "' must not require parameters");
        }
        if (!isType(entry->returnType, TypeKind::Void) &&
            !isType(entry->returnType, TypeKind::Number) &&
            !isType(entry->returnType, TypeKind::Int) &&
            !isType(entry->returnType, TypeKind::Boolean)) {
            throw std::runtime_error("native entry function must return int, number, boolean, or void");
        }
        const std::size_t entryStubBegin = code_.size();
        entryOffset_ = entryStubBegin;
        const std::string uncaughtLabel = "__zp_uncaught_native_exception";
        const std::string entryDoneLabel = "__zp_entry_done";
        if (windowsAbi_) {
            emit8(0x48); emit8(0x83); emit8(0xEC); emit8(40);
            const bool usesGraphicsRuntime = usesGraphicsRuntime_;
            if (usesGraphicsRuntime) {
                leaRip(RCX, globalOffsets_.at(kPendingExceptionGlobal));
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::Exception, true),
                    "zgraphics_runtime.dll");
            }
            if (usesInputRuntime_) {
                leaRip(RCX, globalOffsets_.at(kPendingExceptionGlobal));
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::Exception, false),
                    "zplus_input_runtime.dll");
            }
            if (usesManagedMemory_ && !globalOffsets_.empty()) {
                const std::size_t maskOffset =
                    addString(managedGlobalRootMask());
                leaRip(RCX, 0);
                leaRip(RDX, maskOffset);
                movImm(R8, globalOffsets_.size());
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::ManagedRoots, true),
                    "zgraphics_runtime.dll");
            }
            if (module_.findFunction(zplus::ir::kModuleInitializerName)) {
                emitCall(zplus::ir::kModuleInitializerName);
                loadGlobal(kPendingExceptionGlobal, RAX);
                testRax();
                emitJump(0x85, uncaughtLabel);
            }
            emitCall(entry->name);
            if (isType(entry->returnType, TypeKind::Number)) {
                convertXmmToSignedInteger(RAX, 0);
            } else if (isType(entry->returnType, TypeKind::Void)) {
                movImm(RAX, 0);
            }
            movReg(R10, RAX);
            loadGlobal(kPendingExceptionGlobal, RAX);
            testRax();
            emitJump(0x85, uncaughtLabel);
            movReg(RAX, R10);
            emitJump(0xFF, entryDoneLabel);
            localLabels_[uncaughtLabel] = code_.size();
            loadGlobal(kPendingExceptionGlobal, RCX);
            movImm(RDX, 1);
            emitCall("__zp_write");
            movImm(RAX, 1);
            localLabels_[entryDoneLabel] = code_.size();
            if (usesZGraphicsRuntime_) {
                movStoreRspDisp(32, RAX);
                emitImportCall("zpg_shutdown", "zgraphics_runtime.dll");
                movLoadRspDisp(RCX, 32);
                movReg(RAX, RCX);
            }
            if (usesManagedMemory_) {
                movStoreRspDisp(32, RAX);
                if (!globalOffsets_.empty()) {
                    emitManagedFrameExit();
                }
                emitImportCall("zpg_memory_shutdown", "zgraphics_runtime.dll");
                movLoadRspDisp(RCX, 32);
                movReg(RAX, RCX);
            } else {
                movReg(RCX, RAX);
            }
            emitImportCall("ExitProcess");
            emit8(0x0F); emit8(0x0B);
            const std::size_t writeHelperBegin = code_.size();
            image_.unwindFunctions.push_back({
                entryStubBegin,
                writeHelperBegin,
                40,
                4,
                false
            });
            functionOffsets_["__zp_write"] = code_.size();
            const std::size_t helperStart = code_.size();
            emitWriteHelperWindows();
            image_.unwindFunctions.push_back({
                helperStart,
                code_.size(),
                64,
                8,
                true
            });
        } else {
            if (usesInputRuntime_) {
                leaRip(RDI, globalOffsets_.at(kPendingExceptionGlobal));
                emitImportCall(
                    "zpi_set_exception_slot", "libzplus_input_runtime.so");
            }
            if (usesManagedMemory_ && !globalOffsets_.empty()) {
                leaRip(RDI, 0);
                leaRip(RSI, addString(managedGlobalRootMask()));
                movImm(RDX, globalOffsets_.size());
                emitImportCall(
                    runtimeSymbol(RuntimeAbiKind::ManagedRoots, false),
                    "libzplus_input_runtime.so");
            }
            if (module_.findFunction(zplus::ir::kModuleInitializerName)) {
                emitCall(zplus::ir::kModuleInitializerName);
                loadGlobal(kPendingExceptionGlobal, RAX);
                testRax();
                emitJump(0x85, uncaughtLabel);
            }
            emitCall(entry->name);
            if (isType(entry->returnType, TypeKind::Number)) {
                convertXmmToSignedInteger(RAX, 0);
            } else if (isType(entry->returnType, TypeKind::Void)) {
                movImm(RAX, 0);
            }
            movReg(R10, RAX);
            loadGlobal(kPendingExceptionGlobal, RAX);
            testRax();
            emitJump(0x85, uncaughtLabel);
            movReg(RAX, R10);
            emitJump(0xFF, entryDoneLabel);
            localLabels_[uncaughtLabel] = code_.size();
            loadGlobal(kPendingExceptionGlobal, RDI);
            movImm(RSI, 1);
            emitCall("__zp_write");
            movImm(RAX, 1);
            localLabels_[entryDoneLabel] = code_.size();
            if (usesManagedMemory_) {
                movReg(RBX, RAX);
                if (!globalOffsets_.empty()) {
                    emitImportCall("zpi_pop_roots", "libzplus_input_runtime.so");
                }
                emitImportCall(
                    "zpi_memory_shutdown", "libzplus_input_runtime.so");
                movReg(RAX, RBX);
            }
            movReg(RDI, RAX);
            movImm(RAX, 60);
            emit8(0x0F); emit8(0x05);
            emit8(0x0F); emit8(0x0B);
            functionOffsets_["__zp_write"] = code_.size();
            emitWriteHelperLinux();
        }
    }

    void emitWriteHelperLinux() {
        const std::string loop = "__zp_write_loop";
        const std::string end = "__zp_write_end";
        const std::string finish = "__zp_write_finish";
        emit8(0x55);
        emit8(0x48); emit8(0x89); emit8(0xE5);
        emit8(0x48); emit8(0x83); emit8(0xEC); emit8(16);
        movStore(-8, RDI);
        movStore(-16, RSI);
        movReg(RSI, RDI);
        movImm(RAX, 0);
        localLabels_[loop] = code_.size();
        emit8(0x80);
        emit8(0x3C);
        emit8(0x07);
        emit8(0x00);
        emitJump(0x84, end);
        emit8(0x48); emit8(0xFF); emit8(0xC0);
        emitJump(0xFF, loop);
        localLabels_[end] = code_.size();
        movReg(RDX, RAX);
        movLoad(RSI, -8);
        movImm(RAX, 1);
        movImm(RDI, 1);
        emit8(0x0F); emit8(0x05);
        movLoad(RAX, -16);
        emit8(0x48); emit8(0x83); emit8(0xF8); emit8(0);
        emitJump(0x84, finish);
        leaRip(RSI, addString("\n"));
        movImm(RDX, 1);
        movImm(RAX, 1);
        movImm(RDI, 1);
        emit8(0x0F); emit8(0x05);
        localLabels_[finish] = code_.size();
        emit8(0xC9);
        emit8(0xC3);
        resolveBranchesAtEnd();
    }

    void emitWriteHelperWindows() {
        const std::string loop = "__zp_write_win_loop";
        const std::string textDone = "__zp_write_win_text_done";
        const std::string skipNewline = "__zp_write_win_skip_newline";
        emit8(0x55);
        emit8(0x48); emit8(0x89); emit8(0xE5);
        emit8(0x48); emit8(0x83); emit8(0xEC); emit8(64);
        movStore(-8, RCX);
        movStore(-16, RDX);
        movImm(RAX, 0);
        movReg(R10, RCX);
        localLabels_[loop] = code_.size();
        emit8(0x41); emit8(0x80); emit8(0x3C); emit8(0x02); emit8(0x00);
        emitJump(0x84, textDone);
        emit8(0x48); emit8(0xFF); emit8(0xC0);
        emitJump(0xFF, loop);
        localLabels_[textDone] = code_.size();
        movStore(-24, RAX);
        emit8(0xB9); emit32(static_cast<std::int32_t>(0xFFFFFFF5U));
        emitImportCall("GetStdHandle");
        movReg(RCX, RAX);
        movLoad(RDX, -8);
        movLoad(R8, -24);
        leaRbp(R9, -48);
        movStoreRsp32Zero();
        emitImportCall("WriteFile");
        movLoad(RAX, -16);
        testRax();
        emitJump(0x84, skipNewline);
        emit8(0xB9); emit32(static_cast<std::int32_t>(0xFFFFFFF5U));
        emitImportCall("GetStdHandle");
        movReg(RCX, RAX);
        leaRip(RDX, addString("\n"));
        movImm(R8, 1);
        leaRbp(R9, -48);
        movStoreRsp32Zero();
        emitImportCall("WriteFile");
        localLabels_[skipNewline] = code_.size();
        emit8(0xC9);
        emit8(0xC3);
        resolveBranchesAtEnd();
    }

    void movStoreRsp32Zero() {
        emit8(0x48); emit8(0xC7); emit8(0x44); emit8(0x24); emit8(0x20); emit32(0);
    }

    void resolveBranchesAtEnd() {
        for (const auto& fixup : branchFixups_) {
            const auto found = localLabels_.find(fixup.target);
            if (found == localLabels_.end()) {
                throw std::runtime_error("native backend: unresolved generated label '" + fixup.target + "'");
            }
            patchRelative(fixup.offset, found->second);
        }
        branchFixups_.clear();
        localLabels_.clear();
    }

    void patchRelative(std::size_t displacementOffset, std::size_t targetOffset) {
        X64Encoder encoder(code_);
        encoder.patchRel32(displacementOffset, targetOffset);
    }

    void resolveFunctionCalls() {
        for (const auto& fixup : callFixups_) {
            const auto found = functionOffsets_.find(fixup.target);
            if (found == functionOffsets_.end()) {
                if (allowExternalFunctions_) {
                    image_.callFixups.push_back(
                        {fixup.offset, fixup.target});
                    continue;
                }
                throw std::runtime_error("native backend: unresolved function '" + fixup.target + "'");
            }
            patchRelative(fixup.offset, found->second);
        }
        callFixups_.clear();
        for (const auto& fixup : addressFixups_) {
            const auto found = functionOffsets_.find(fixup.target);
            if (found == functionOffsets_.end()) {
                if (allowExternalFunctions_) {
                    image_.addressFixups.push_back(
                        {fixup.offset, fixup.target});
                    continue;
                }
                throw std::runtime_error(
                    "native backend: unresolved function address '" +
                    fixup.target + "'");
            }
            patchRelative(fixup.offset, found->second);
        }
        addressFixups_.clear();
    }

    const Module& module_;
    bool windowsAbi_;
    MachineCode code_;
    MachineCode data_;
    NativeImage image_;
    std::unordered_map<std::string, std::int32_t> slots_;
    std::unordered_map<std::string, AggregateStackStorage> aggregateStorage_;
    std::unordered_map<std::string, std::uint8_t> xmmRegisters_;
    std::unordered_set<std::string> stringSlots_;
    std::unordered_set<std::string> dynamicValues_;
    std::vector<ManagedRootSlot> managedRootSlots_;
    std::unordered_map<std::string, std::unordered_set<std::string>>
        rootAliasTargets_;
    std::unordered_map<std::string, std::vector<std::string>>
        rootAliasSources_;
    std::vector<std::uint8_t> currentRootMask_;
    std::unordered_map<std::string, std::string> valueTypes_;
    std::unordered_map<std::string, std::string> globalTypes_;
    std::unordered_map<std::string, std::size_t> temporaryUseCounts_;
    std::unordered_map<std::string, std::size_t> localLabels_;
    std::unordered_map<std::string, std::size_t> functionOffsets_;
    std::unordered_map<std::string, std::size_t> stringOffsets_;
    std::unordered_map<std::string, std::size_t> globalOffsets_;
    std::unordered_map<std::string, HandlerSite> handlerSites_;
    std::vector<DeferredSite> deferredSites_;
    std::unordered_map<std::string, std::size_t> deferredSiteIndices_;
    std::unordered_map<std::string, std::vector<std::string>> deferredByScope_;
    std::unordered_map<std::string, std::size_t> scopeDepths_;
    std::unordered_set<std::string> errorBindings_;
    std::vector<BranchFixup> branchFixups_;
    std::vector<CallFixup> callFixups_;
    std::vector<AddressFixup> addressFixups_;
    std::vector<NativeImage::RelativeFixup> dataFixups_;
    std::vector<NativeImage::ImportFixup> importFixups_;
    std::int32_t stackSize_ = 0;
    std::int32_t rootMaskDisplacement_ = 0;
    std::size_t rootMaskLength_ = 0;
    std::size_t entryOffset_ = 0;
    std::size_t uniqueLabel_ = 0;
    bool usesZGraphicsRuntime_ = false;
    bool usesGraphicsRuntime_ = false;
    bool usesManagedMemory_ = false;
    bool usesInputRuntime_ = false;
    bool allowExternalFunctions_ = false;
    bool objectMode_ = false;
    bool freestanding_ = false;
};

} // namespace

NativeImage generateX64(
    const zplus::ir::Module& module,
    bool windowsAbi,
    bool allowExternalFunctions,
    bool objectMode,
    bool freestanding
) {
    Module optimizedModule = module;
    zplus::ir::optimizeModule(optimizedModule);
    const NativeTarget target = windowsAbi
        ? NativeTarget::windowsX64()
        : NativeTarget::linuxX64();
    const MachineModule machineModule =
        lowerSourceModuleToMachineIR(optimizedModule, target);
    const std::vector<std::string> machineDiagnostics =
        verifyMachineModule(machineModule);
    if (!machineDiagnostics.empty()) {
        throw std::runtime_error(
            "native backend: invalid machine IR: " +
            machineDiagnostics.front());
    }
    MachineModule allocatableMachineModule = machineModule;
    const MachineAllocationResult allocation =
        allocateMachineModule(allocatableMachineModule);
    for (const MachineAllocation& entry : allocation.allocations) {
        if (entry.spilled) {
            // Spills remain represented and will be reconciled by the
            // existing frame allocator until full machine lowering is active.
        }
    }
    const AbiRegisterSet abi = registerSetFor(target);
    (void)buildNativeFrame(
        target,
        0,
        std::count_if(
            allocation.allocations.begin(),
            allocation.allocations.end(),
            [](const MachineAllocation& entry) { return entry.spilled; }),
        0,
        abi.calleeSavedIntegerRegisters,
        abi.calleeSavedFloatingRegisters);
    return CodeGenerator(
        optimizedModule,
        windowsAbi,
        allowExternalFunctions,
        objectMode,
        freestanding).generate();
}

} // namespace zplus::backend::native
