#pragma once

#include "../parser/AST.hpp"
#include "../semantic/BuiltinRegistry.hpp"
#include "../semantic/Type.hpp"

#include <cstddef>
#include <array>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace zplus::ir {

inline constexpr char kTopLevelEntryName[] = "__zplus_top_level_entry";
inline constexpr char kModuleInitializerName[] = "__zplus_module_init";
inline constexpr std::size_t kInvalidRuntimeSlot =
    std::numeric_limits<std::size_t>::max();
inline constexpr std::size_t kInvalidFunctionIndex =
    std::numeric_limits<std::size_t>::max();

enum class ResultBehavior { Never, Optional, Required };
enum class ControlFlowKind {
    None,
    Branch,
    ConditionalBranch,
    Switch,
    Return,
    Throw,
    ExceptionSetup,
    ExceptionCleanup
};

// Keep names, result behavior, and control-flow metadata in one table.
#define ZPLUS_IR_OPCODE_LIST(X) \
    X(Add, "add", Required, None) \
    X(Sub, "sub", Required, None) \
    X(Mul, "mul", Required, None) \
    X(Div, "div", Required, None) \
    X(Mod, "mod", Required, None) \
    X(AddAssign, "add_assign", Never, None) \
    X(SubAssign, "sub_assign", Never, None) \
    X(MulAssign, "mul_assign", Never, None) \
    X(DivAssign, "div_assign", Never, None) \
    X(ModAssign, "mod_assign", Never, None) \
    X(AndAssign, "and_assign", Never, None) \
    X(OrAssign, "or_assign", Never, None) \
    X(XorAssign, "xor_assign", Never, None) \
    X(ShiftLeftAssign, "shl_assign", Never, None) \
    X(ShiftRightAssign, "shr_assign", Never, None) \
    X(And, "and", Required, None) \
    X(Or, "or", Required, None) \
    X(Not, "not", Required, None) \
    X(CmpEq, "cmp_eq", Required, None) \
    X(CmpNe, "cmp_ne", Required, None) \
    X(CmpLt, "cmp_lt", Required, None) \
    X(CmpLe, "cmp_le", Required, None) \
    X(CmpGt, "cmp_gt", Required, None) \
    X(CmpGe, "cmp_ge", Required, None) \
    X(BitAnd, "bitand", Required, None) \
    X(BitOr, "bitor", Required, None) \
    X(BitXor, "bitxor", Required, None) \
    X(ShiftLeft, "shl", Required, None) \
    X(ShiftRight, "shr", Required, None) \
    X(Is, "is", Required, None) \
    X(Store, "store", Never, None) \
    X(StoreIndirect, "store_indirect", Never, None) \
    X(Alloc, "alloc", Never, None) \
    X(StructNew, "struct_new", Required, None) \
    X(Freeze, "freeze", Never, None) \
    X(ScopePush, "scope_push", Never, None) \
    X(ScopePop, "scope_pop", Never, None) \
    X(Ret, "ret", Never, Return) \
    X(Throw, "throw", Never, Throw) \
    X(Branch, "br", Never, Branch) \
    X(TryPush, "try_push", Never, ExceptionSetup) \
    X(TryPop, "try_pop", Never, ExceptionCleanup) \
    X(DeferPush, "defer_push", Never, None) \
    X(ConditionalBranch, "condbr", Never, ConditionalBranch) \
    X(Switch, "switch", Never, Switch) \
    X(Move, "mov", Required, None) \
    X(PointerCast, "pointer_cast", Required, None) \
    X(FunctionRef, "function_ref", Required, None) \
    X(CallIndirect, "call_indirect", Optional, None) \
    X(ClosureCreate, "closure_create", Required, None) \
    X(Dec, "dec", Never, None) \
    X(Param, "param", Never, None) \
    X(Index, "index", Required, None) \
    X(IndexStore, "index_store", Never, None) \
    X(Member, "member", Required, None) \
    X(MemberPointer, "member_ptr", Required, None) \
    X(MemberStore, "member_store", Never, None) \
    X(Select, "select", Required, None) \
    X(Call, "call", Optional, None) \
    X(Array, "array", Required, None) \
    X(Load, "load", Required, None) \
    X(AddressOf, "address_of", Required, None) \
    X(Neg, "neg", Required, None) \
    X(ConvertInt, "convert_int", Required, None) \
    X(Pos, "pos", Required, None) \
    X(BitNot, "bitnot", Required, None) \
    X(PreInc, "pre_inc", Required, None) \
    X(PostInc, "post_inc", Required, None) \
    X(PreDec, "pre_dec", Required, None) \
    X(PostDec, "post_dec", Required, None) \
    X(Import, "import", Never, None)

enum class Opcode {
    Invalid,
#define ZPLUS_OPCODE_ENUM(name, text, result, flow) name,
    ZPLUS_IR_OPCODE_LIST(ZPLUS_OPCODE_ENUM)
#undef ZPLUS_OPCODE_ENUM
};

struct OpcodeMetadata {
    Opcode opcode;
    std::string_view name;
    ResultBehavior result;
    ControlFlowKind controlFlow;
};

inline constexpr auto kOpcodeMetadata = std::array{
#define ZPLUS_OPCODE_METADATA(name, text, result, flow) \
    OpcodeMetadata{Opcode::name, text, ResultBehavior::result, ControlFlowKind::flow},
    ZPLUS_IR_OPCODE_LIST(ZPLUS_OPCODE_METADATA)
#undef ZPLUS_OPCODE_METADATA
};

inline constexpr const OpcodeMetadata* opcodeMetadata(Opcode opcode) noexcept {
    for (const auto& metadata : kOpcodeMetadata) {
        if (metadata.opcode == opcode) return &metadata;
    }
    return nullptr;
}

inline constexpr std::string_view opcodeToString(Opcode opcode) noexcept {
    const auto* metadata = opcodeMetadata(opcode);
    return metadata ? metadata->name : std::string_view{};
}

inline constexpr bool isValidOpcode(Opcode opcode) noexcept {
    return opcodeMetadata(opcode) != nullptr;
}

inline constexpr bool isTerminatorOpcode(Opcode opcode) noexcept {
    const auto* metadata = opcodeMetadata(opcode);
    if (!metadata) return false;
    return metadata->controlFlow == ControlFlowKind::Branch ||
           metadata->controlFlow == ControlFlowKind::ConditionalBranch ||
           metadata->controlFlow == ControlFlowKind::Switch ||
           metadata->controlFlow == ControlFlowKind::Return ||
           metadata->controlFlow == ControlFlowKind::Throw;
}

inline constexpr bool isControlFlowOpcode(Opcode opcode) noexcept {
    const auto* metadata = opcodeMetadata(opcode);
    return metadata && metadata->controlFlow != ControlFlowKind::None;
}

inline constexpr bool opcodeRequiresResult(Opcode opcode) noexcept {
    const auto* metadata = opcodeMetadata(opcode);
    return metadata && metadata->result == ResultBehavior::Required;
}

inline constexpr bool opcodeAllowsResult(Opcode opcode) noexcept {
    const auto* metadata = opcodeMetadata(opcode);
    return metadata && metadata->result != ResultBehavior::Never;
}

inline constexpr bool isComparisonOpcode(Opcode opcode) noexcept {
    return opcode == Opcode::CmpEq || opcode == Opcode::CmpNe ||
           opcode == Opcode::CmpLt || opcode == Opcode::CmpLe ||
           opcode == Opcode::CmpGt || opcode == Opcode::CmpGe;
}

inline constexpr bool isCompoundAssignmentOpcode(Opcode opcode) noexcept {
    return opcode == Opcode::AddAssign || opcode == Opcode::SubAssign ||
           opcode == Opcode::MulAssign || opcode == Opcode::DivAssign ||
           opcode == Opcode::ModAssign || opcode == Opcode::AndAssign ||
           opcode == Opcode::OrAssign || opcode == Opcode::XorAssign ||
           opcode == Opcode::ShiftLeftAssign ||
           opcode == Opcode::ShiftRightAssign;
}

inline std::optional<Opcode> opcodeFromString(std::string_view name) noexcept {
    for (const auto& metadata : kOpcodeMetadata) {
        if (metadata.name == name) return metadata.opcode;
    }
    return std::nullopt;
}

#undef ZPLUS_IR_OPCODE_LIST


struct Value {

    enum class Kind {
        Unknown,
        Identifier,
        Number,
        String,
        Character,
        Boolean,
        Null
    };

    std::string name;
    Kind kind = Kind::Unknown;
    std::size_t runtimeSlot = kInvalidRuntimeSlot;
    bool globalSlot = false;
    double numericValue = 0.0;
    bool hasNumericValue = false;
    zplus::semantic::Type type;

    Value() = default;

    explicit Value(std::string value, Kind valueKind = Kind::Unknown)
        : name(std::move(value)),
          kind(valueKind) {
    }

    bool empty() const noexcept {
        return name.empty();
    }
};


struct Instruction {
    std::string result;
    zplus::semantic::Type resultType;
    bool resultTypeIsResolved = false;

    std::vector<Value> operands;

    std::string comment;

    zplus::ast::Location location;
    std::size_t resultSlot = kInvalidRuntimeSlot;
    std::size_t calleeFunctionIndex = kInvalidFunctionIndex;
    std::vector<zplus::semantic::Type> genericTypeArguments;
    std::string scopeId;
    std::string siteId;
    std::size_t scopeDepth = 0;
    std::size_t handlerScopeDepth = 0;

    Instruction() = default;

    explicit Instruction(Opcode op) {
        setOpcode(op);
    }

    Instruction(Opcode op, std::string resultName, std::vector<Value> args = {})
        : result(std::move(resultName)), operands(std::move(args)) {
        setOpcode(op);
    }

    Opcode opcode() const noexcept {
        return opcode_;
    }

    std::string_view opcodeName() const noexcept {
        return opcodeToString(opcode_);
    }

    void setOpcode(Opcode value) {
        if (!isValidOpcode(value)) {
            throw std::invalid_argument("cannot set an invalid IR opcode");
        }
        opcode_ = value;
        removed_ = false;
    }

    bool isEmpty() const noexcept {
        return removed_;
    }

    void markRemoved() noexcept {
        opcode_ = Opcode::Invalid;
        removed_ = true;
    }

    bool hasResult() const noexcept {
        return !result.empty();
    }

    bool hasOperands() const noexcept {
        return !operands.empty();
    }

private:
    Opcode opcode_ = Opcode::Invalid;
    bool removed_ = false;
};


struct BasicBlock {

    std::string label;

    std::vector<Instruction> instructions;

    BasicBlock() = default;

    explicit BasicBlock(
        std::string name
    )
        : label(std::move(name)) {
    }

    void emit(
        Instruction instruction
    ) {
        instructions.push_back(
            std::move(instruction)
        );
    }

    bool empty() const noexcept {
        return instructions.empty();
    }

    Instruction* lastInstruction() noexcept {

        if (instructions.empty()) {
            return nullptr;
        }

        return &instructions.back();
    }

    const Instruction* lastInstruction() const noexcept {

        if (instructions.empty()) {
            return nullptr;
        }

        return &instructions.back();
    }
};


struct Parameter {

    std::string name;

    zplus::semantic::Type type;

    std::string defaultFunction;
    std::size_t runtimeSlot = kInvalidRuntimeSlot;

    Parameter() = default;

    Parameter(
        std::string n,
        zplus::semantic::Type t = {}
    )
        : name(std::move(n)),
          type(std::move(t)) {
    }

    bool valid() const noexcept {
        return !name.empty();
    }
};


struct Function {

    std::string name;

    zplus::ast::Location location;

    std::vector<Parameter> parameters;
    std::vector<zplus::semantic::GenericTypeParameter> genericParameters;

    zplus::semantic::Type returnType = zplus::semantic::Type::voidType();

    // deque keeps references stable while IRBuilder appends blocks.
    std::deque<BasicBlock> blocks;
    std::size_t runtimeSlotCount = 0;
    std::size_t requiredParameterCount = 0;

    bool external = false;
    std::string externalName;
    zplus::semantic::CallingConvention callingConvention =
        zplus::semantic::CallingConvention::Target;

    bool isInterrupt = false;
    std::optional<std::uint16_t> interruptVector;

    bool isBuiltin = false;

    zplus::semantic::Type signature() const {
        std::vector<zplus::semantic::Type> parameterTypes;
        parameterTypes.reserve(parameters.size());
        for (const Parameter& parameter : parameters) {
            parameterTypes.push_back(parameter.type);
        }
        zplus::semantic::Type result =
            zplus::semantic::Type::function(
                parameterTypes, returnType, genericParameters, isInterrupt);
        result.requiredParameterCount = requiredParameterCount;
        return result;
    }


    BasicBlock* entryBlock() noexcept {

        if (blocks.empty()) {
            return nullptr;
        }

        return &blocks.front();
    }

    const BasicBlock* entryBlock() const noexcept {

        if (blocks.empty()) {
            return nullptr;
        }

        return &blocks.front();
    }


    BasicBlock& createBlock(
        std::string label
    ) {

        blocks.emplace_back(
            std::move(label)
        );

        return blocks.back();
    }
};

struct StructField {
    std::string name;
    zplus::semantic::Type type;
    Value defaultValue;
    bool hasDefault = false;
    std::size_t explicitAlignment = 0;
};

struct StructType {
    std::string name;
    std::vector<zplus::semantic::GenericTypeParameter> genericParameters;
    std::vector<StructField> fields;
    bool packed = false;
    bool nativeLayout = false;
    std::size_t explicitAlignment = 0;
    bool isExtern = false;
    std::string externalName;
};

struct GlobalVariableMetadata {
    std::string name;
    std::string externalName;
    std::string sectionName;
    std::size_t alignment = 1;
    bool isExtern = false;
    bool isReadOnly = false;
    bool isPublic = false;
};


struct Module {

    std::string name;
    zplus::semantic::BuiltinRegistry builtinRegistry;

    std::vector<Instruction> globals;

    std::vector<std::string> globalVariables;
    std::vector<GlobalVariableMetadata> globalVariableMetadata;
    std::size_t runtimeGlobalSlotCount = 0;

    // deque keeps references stable while IRBuilder appends functions.
    std::deque<Function> functions;

    std::unordered_map<std::string, std::string> functionAliases;

    std::unordered_map<std::string, std::string> variableAliases;
    std::unordered_map<std::string, std::string> structAliases;

    std::vector<std::string> strings;

    std::vector<std::string> types;
    std::vector<StructType> structTypes;
    std::unordered_map<std::string, Value> enumConstants;

    const StructType* findStructType(const std::string& typeName) const noexcept {
        const auto alias = structAliases.find(typeName);
        const std::string& resolved =
            alias == structAliases.end() ? typeName : alias->second;
        for (const auto& type : structTypes) {
            if (type.name == resolved) return &type;
        }
        return nullptr;
    }

    std::size_t structTypeId(const std::string& typeName) const noexcept {
        const auto alias = structAliases.find(typeName);
        const std::string& resolved =
            alias == structAliases.end() ? typeName : alias->second;
        for (std::size_t i = 0; i < structTypes.size(); ++i) {
            if (structTypes[i].name == resolved) return i + 1;
        }
        return 0;
    }

    const StructType* findStructTypeById(std::size_t id) const noexcept {
        return id != 0 && id <= structTypes.size()
            ? &structTypes[id - 1]
            : nullptr;
    }

    const Value* findEnumConstant(const std::string& constantName) const noexcept {
        const auto found = enumConstants.find(constantName);
        return found == enumConstants.end() ? nullptr : &found->second;
    }


    Function* findFunction(
        const std::string& functionName
    ) noexcept {

        for (auto& function : functions) {

            if (function.name == functionName) {
                return &function;
            }
        }

        const auto alias = functionAliases.find(functionName);
        if (alias != functionAliases.end()) {
            for (auto& function : functions) {
                if (function.name == alias->second) return &function;
            }
        }

        return nullptr;
    }

    const Function* findFunction(
        const std::string& functionName
    ) const noexcept {

        for (const auto& function : functions) {

            if (function.name == functionName) {
                return &function;
            }
        }

        const auto alias = functionAliases.find(functionName);
        if (alias != functionAliases.end()) {
            for (const auto& function : functions) {
                if (function.name == alias->second) return &function;
            }
        }

        return nullptr;
    }


    Function& createFunction(
        std::string functionName
    ) {

        functions.emplace_back();

        functions.back().name =
            std::move(functionName);

        return functions.back();
    }


    void addString(
        std::string value
    ) {

        strings.push_back(
            std::move(value)
        );
    }


    void addType(
        std::string type
    ) {

        types.push_back(
            std::move(type)
        );
    }

    std::string resolveVariable(const std::string& valueName) const {
        const auto alias = variableAliases.find(valueName);
        return alias == variableAliases.end() ? valueName : alias->second;
    }

    std::string resolveFunction(const std::string& functionName) const {
        const auto alias = functionAliases.find(functionName);
        return alias == functionAliases.end() ? functionName : alias->second;
    }
};


class IRBuilder {

public:

    Module build(
        const zplus::ast::Program& program
    ) const;

    Module build(
        const zplus::ast::Program& program,
        const zplus::semantic::BuiltinRegistry& builtinRegistry
    ) const;


private:


    void buildProgram(
        const zplus::ast::Program& program,
        Module& module
    ) const;


    void buildStatement(
        const zplus::ast::Statement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildStart(
        const zplus::ast::StartStatement& statement,
        Module& module,
        Function& function
    ) const;

    void buildVariable(
        const zplus::ast::VariableDeclaration& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildExpressionStatement(
        const zplus::ast::ExpressionStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildReturn(
        const zplus::ast::ReturnStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildThrow(
        const zplus::ast::ThrowStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildTry(
        const zplus::ast::TryStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildDefer(
        const zplus::ast::DeferStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildScopedStatements(
        const std::vector<zplus::ast::Stmt>& statements,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildIf(
        const zplus::ast::IfStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildWhile(
        const zplus::ast::WhileStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildRepeat(
        const zplus::ast::RepeatStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildFor(
        const zplus::ast::ForStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildBreak(
        const zplus::ast::BreakStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildContinue(
        const zplus::ast::ContinueStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildFunction(
        const zplus::ast::FunctionDeclaration& statement,
        Module& module
    ) const;

    void prepareFunction(
        const zplus::ast::FunctionDeclaration& statement,
        Module& module
    ) const;

    void buildSwitch(
        const zplus::ast::SwitchStatement& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildStruct(
        const zplus::ast::StructDeclaration& statement,
        Module& module
    ) const;

    void buildClass(
        const zplus::ast::ClassDeclaration& statement,
        Module& module
    ) const;

    void buildEnum(
        const zplus::ast::EnumDeclaration& statement,
        Module& module
    ) const;

    void buildNamespace(
        const zplus::ast::NamespaceDeclaration& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void buildImport(
        const zplus::ast::ImportDeclaration& statement,
        Module& module
    ) const;

    void buildExport(
        const zplus::ast::ExportDeclaration& statement,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;


    Value buildExpression(
        const zplus::ast::Expression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildLiteral(
        const zplus::ast::Literal& expression
    ) const;

    Value buildIdentifier(
        const zplus::ast::Identifier& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildUnary(
        const zplus::ast::UnaryExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildBinary(
        const zplus::ast::BinaryExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildAssignment(
        const zplus::ast::AssignmentExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    bool hasInlineAggregateLayout(
        const Module& module,
        const zplus::semantic::Type& type
    ) const;

    Value buildAggregateSourceAddress(
        const zplus::ast::Expression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    void emitAggregateCopy(
        const Module& module,
        const zplus::semantic::Type& type,
        const Value& destination,
        const Value& source,
        const zplus::ast::Location& location,
        BasicBlock*& currentBlock
    ) const;

    Value buildNativeStructValue(
        const StructType& structure,
        const zplus::semantic::Type& type,
        const std::vector<Value>& fields,
        Module& module,
        BasicBlock*& currentBlock,
        const zplus::ast::Location& location
    ) const;

    Value buildConditional(
        const zplus::ast::ConditionalExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildLambda(
        const zplus::ast::LambdaExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildCall(
        const zplus::ast::CallExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildIndex(
        const zplus::ast::IndexExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildMember(
        const zplus::ast::MemberExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildArray(
        const zplus::ast::ArrayExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;

    Value buildTuple(
        const zplus::ast::TupleExpression& expression,
        Module& module,
        Function& function,
        BasicBlock*& currentBlock
    ) const;


    BasicBlock& createBlock(
        Function& function,
        const std::string& prefix
    ) const;

    std::string nextTemporary() const;

    std::string nextLabel(
        const std::string& prefix
    ) const;


private:


    mutable std::size_t temporaryCounter_ = 0;

    mutable std::size_t labelCounter_ = 0;

    mutable std::size_t defaultFunctionCounter_ = 0;

    mutable std::size_t lambdaCounter_ = 0;

    mutable std::vector<std::string> breakTargets_;

    mutable std::vector<std::size_t> breakScopeDepths_;

    mutable std::vector<std::string> continueTargets_;

    mutable std::vector<std::size_t> loopScopeDepths_;

    mutable std::size_t deferScopeDepth_ = 0;
    mutable std::vector<std::string> deferScopeIds_;

    mutable zplus::ast::Location currentLocation_;
};

} // namespace zplus::ir
