#include "ir/IRVerifier.hpp"
#include "semantic/Analyzer.hpp"

#include <iostream>

namespace {

using zplus::ir::Opcode;

bool validReturnIsAccepted() {
    zplus::ir::Module module;
    auto& function = module.createFunction("main");
    function.returnType = zplus::semantic::Type::number();
    auto& entry = function.createBlock("entry");
    zplus::ir::Value value{"1", zplus::ir::Value::Kind::Number};
    value.type = zplus::semantic::Type::number();
    entry.emit(zplus::ir::Instruction{Opcode::Ret, {}, {value}});
    return zplus::ir::verifyModule(module).empty();
}

bool invalidReturnIsRejected() {
    zplus::ir::Module module;
    auto& function = module.createFunction("main");
    function.returnType = zplus::semantic::Type::number();
    auto& entry = function.createBlock("entry");
    zplus::ir::Value value{"wrong", zplus::ir::Value::Kind::String};
    value.type = zplus::semantic::Type::string();
    entry.emit(zplus::ir::Instruction{Opcode::Ret, {}, {value}});
    const auto diagnostics = zplus::ir::verifyModule(module);
    return !diagnostics.empty() &&
        diagnostics.front().category == zplus::DiagnosticCategory::IR;
}

bool unreachableImplicitReturnIsAccepted() {
    zplus::ir::Module module;
    auto& function = module.createFunction("choose");
    function.returnType = zplus::semantic::Type::number();
    auto& entry = function.createBlock("entry");
    auto& thenBlock = function.createBlock("then");
    auto& elseBlock = function.createBlock("else");
    function.createBlock("unreachable-join");

    zplus::ir::Value condition{"true", zplus::ir::Value::Kind::Boolean};
    condition.type = zplus::semantic::Type::boolean();
    entry.emit(zplus::ir::Instruction{
        Opcode::ConditionalBranch, {}, {condition, zplus::ir::Value{"then"},
                       zplus::ir::Value{"else"}}});
    zplus::ir::Value thenValue{"1", zplus::ir::Value::Kind::Number};
    thenValue.type = zplus::semantic::Type::number();
    thenBlock.emit(zplus::ir::Instruction{Opcode::Ret, {}, {thenValue}});
    zplus::ir::Value elseValue{"2", zplus::ir::Value::Kind::Number};
    elseValue.type = zplus::semantic::Type::number();
    elseBlock.emit(zplus::ir::Instruction{Opcode::Ret, {}, {elseValue}});
    function.blocks.back().emit(zplus::ir::Instruction{Opcode::Ret});

    return zplus::ir::verifyModule(module).empty();
}

bool invalidCallIsRejected() {
    zplus::ir::Module module;
    auto& callee = module.createFunction("callee");
    callee.parameters.emplace_back("value", zplus::semantic::Type::number());
    callee.requiredParameterCount = 1;
    auto& calleeEntry = callee.createBlock("entry");
    calleeEntry.emit(zplus::ir::Instruction{Opcode::Ret});

    auto& caller = module.createFunction("caller");
    auto& callerEntry = caller.createBlock("entry");
    zplus::ir::Instruction call{Opcode::Call, "%result"};
    call.resultType = zplus::semantic::Type::number();
    call.operands.emplace_back("callee", zplus::ir::Value::Kind::Identifier);
    zplus::ir::Value argument{"wrong", zplus::ir::Value::Kind::String};
    argument.type = zplus::semantic::Type::string();
    call.operands.push_back(argument);
    callerEntry.emit(std::move(call));
    callerEntry.emit(zplus::ir::Instruction{Opcode::Ret});

    const auto diagnostics = zplus::ir::verifyModule(module);
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.message.find("incompatible IR type") != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool genericTypesUnifyAndSubstitute() {
    const zplus::semantic::Type parameter =
        zplus::semantic::Type::typeParameter("T");
    const zplus::semantic::Type pattern =
        zplus::semantic::Type::custom(
            "Box", {zplus::semantic::Type::array(parameter)});
    const zplus::semantic::Type actual =
        zplus::semantic::Type::custom(
            "Box", {zplus::semantic::Type::array(
                       zplus::semantic::Type::number())});
    zplus::semantic::TypeSubstitution substitutions;
    if (!zplus::semantic::unify(pattern, actual, substitutions)) return false;
    if (!zplus::semantic::typesEqual(
            zplus::semantic::substitute(pattern, substitutions), actual)) {
        return false;
    }

    zplus::semantic::TypeSubstitution chained{
        {"T", zplus::semantic::Type::typeParameter("U")},
        {"U", zplus::semantic::Type::number()}
    };
    if (!zplus::semantic::typesEqual(
            zplus::semantic::substitute(
                zplus::semantic::Type::array(parameter), chained),
            zplus::semantic::Type::array(zplus::semantic::Type::number()))) {
        return false;
    }

    zplus::semantic::TypeSubstitution recursive;
    if (zplus::semantic::unify(
            parameter,
            zplus::semantic::Type::array(parameter),
            recursive)) {
        return false;
    }

    const auto genericFunction = zplus::semantic::Type::function(
        {zplus::semantic::Type::array(parameter)}, parameter);
    const auto concreteFunction = zplus::semantic::Type::function(
        {zplus::semantic::Type::array(zplus::semantic::Type::number())},
        zplus::semantic::Type::number());
    zplus::semantic::TypeSubstitution functionSubstitution;
    return zplus::semantic::unify(
        genericFunction, concreteFunction, functionSubstitution) &&
        zplus::semantic::typesEqual(
            zplus::semantic::substitute(genericFunction, functionSubstitution),
            concreteFunction);
}

bool builtinMetadataCoversInterpreterAliasesAndNativeAvailability() {
    zplus::ast::Program program;
    zplus::semantic::Analyzer analyzer;
    if (!analyzer.analyze(program)) return false;
    const auto& registry = analyzer.builtinRegistry();
    const auto* print = registry.find("print");
    const auto* println = registry.find("println");
    const auto* time = registry.find("time");
    const auto* read = registry.find("read");
    const auto* audio = registry.find("__zaudio_play");
    const auto* arrays = registry.find("length");
    if (!print || !println || !time || !read || !audio || !arrays) {
        return false;
    }
    return print->variadic && println->variadic &&
        print->minimumArgumentCount() == 0 &&
        println->minimumArgumentCount() == 0 &&
        print->signature.returnType &&
        print->signature.returnType->kind == zplus::semantic::TypeKind::Void &&
        time->minimumArgumentCount() == 0 &&
        time->signature.returnType &&
        time->signature.returnType->kind == zplus::semantic::TypeKind::Number &&
        print->nativeAvailability ==
            zplus::semantic::NativeAvailability::InterpreterOnly &&
        read->nativeAvailability ==
            zplus::semantic::NativeAvailability::WindowsAndLinuxX64 &&
        audio->nativeAvailability ==
            zplus::semantic::NativeAvailability::WindowsAndLinuxX64 &&
        arrays->nativeAvailability ==
            zplus::semantic::NativeAvailability::WindowsAndLinuxX64;
}

bool invalidBranchTargetIsRejected() {
    zplus::ir::Module module;
    auto& function = module.createFunction("main");
    auto& entry = function.createBlock("entry");
    entry.emit(zplus::ir::Instruction{
        Opcode::Branch, {}, {zplus::ir::Value{"missing"}}});
    const auto diagnostics = zplus::ir::verifyModule(module);
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.message.find("invalid target label") != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool unknownOpcodeIsRejected() {
    zplus::ir::Module module;
    auto& function = module.createFunction("main");
    auto& entry = function.createBlock("entry");
    entry.emit(zplus::ir::Instruction{});
    const auto diagnostics = zplus::ir::verifyModule(module);
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.message.find("unknown IR opcode") != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool switchTargetsAreValidated() {
    zplus::ir::Module module;
    auto& function = module.createFunction("main");
    auto& entry = function.createBlock("entry");
    entry.emit(zplus::ir::Instruction{
        Opcode::Switch, {},
        {zplus::ir::Value{"1"}, zplus::ir::Value{"1"},
         zplus::ir::Value{"missing-case"}, zplus::ir::Value{"missing-default"}}});
    const auto diagnostics = zplus::ir::verifyModule(module);
    bool foundCase = false;
    bool foundDefault = false;
    for (const auto& diagnostic : diagnostics) {
        foundCase |= diagnostic.message.find("invalid case target") != std::string::npos;
        foundDefault |= diagnostic.message.find("invalid default target") != std::string::npos;
    }
    return foundCase && foundDefault;
}

bool interruptMetadataIsValidated() {
    zplus::ir::Module module;
    auto& first = module.createFunction("firstHandler");
    first.isInterrupt = true;
    first.interruptVector = 14;
    first.createBlock("entry").emit(zplus::ir::Instruction{Opcode::Ret});

    auto& second = module.createFunction("secondHandler");
    second.isInterrupt = true;
    second.interruptVector = 14;
    second.createBlock("entry").emit(zplus::ir::Instruction{Opcode::Ret});

    const auto diagnostics = zplus::ir::verifyModule(module);
    bool foundPairing = false;
    bool foundDuplicate = false;
    for (const auto& diagnostic : diagnostics) {
        foundPairing |= diagnostic.message.find(
            "interrupt vector and hardware error-code parameter do not match") !=
            std::string::npos;
        foundDuplicate |= diagnostic.message.find(
            "interrupt vector is assigned to more than one function") !=
            std::string::npos;
    }
    return foundPairing && foundDuplicate;
}

bool opcodeMetadataAndMutationAreConsistent() {
    using zplus::ir::ResultBehavior;
    for (const auto& metadata : zplus::ir::kOpcodeMetadata) {
        const Opcode opcode = metadata.opcode;
        const auto parsed = zplus::ir::opcodeFromString(metadata.name);
        zplus::ir::Instruction typed{opcode, "%value"};
        if (!zplus::ir::isValidOpcode(opcode) || !parsed || *parsed != opcode ||
            zplus::ir::opcodeToString(*parsed) != metadata.name ||
            typed.opcode() != opcode || typed.result != "%value" ||
            typed.opcodeName() != metadata.name) {
            std::cerr << "typed opcode conversion failed\n";
            return false;
        }
    }
    const auto isTerminator = [](Opcode opcode) {
        return zplus::ir::isTerminatorOpcode(opcode);
    };
    if (!isTerminator(Opcode::Branch) || !isTerminator(Opcode::ConditionalBranch) ||
        !isTerminator(Opcode::Switch) || !isTerminator(Opcode::Ret) ||
        !isTerminator(Opcode::Throw) || isTerminator(Opcode::TryPush) ||
        isTerminator(Opcode::TryPop) ||
        zplus::ir::isControlFlowOpcode(Opcode::Add) ||
        !zplus::ir::isControlFlowOpcode(Opcode::TryPush) ||
        !zplus::ir::isControlFlowOpcode(Opcode::TryPop) ||
        zplus::ir::opcodeMetadata(Opcode::Call)->result != ResultBehavior::Optional ||
        zplus::ir::opcodeMetadata(Opcode::Ret)->result != ResultBehavior::Never ||
        zplus::ir::opcodeMetadata(Opcode::Branch)->result != ResultBehavior::Never ||
        zplus::ir::opcodeMetadata(Opcode::Add)->result != ResultBehavior::Required) {
        std::cerr << "opcode metadata classification failed\n";
        return false;
    }

    zplus::ir::Instruction instruction{Opcode::Add};
    instruction.setOpcode(Opcode::Ret);
    if (instruction.opcode() != Opcode::Ret || instruction.opcodeName() != "ret") {
        std::cerr << "typed opcode mutation failed\n";
        return false;
    }
    try {
        instruction.setOpcode(static_cast<Opcode>(255));
        std::cerr << "invalid enum mutation was accepted\n";
        return false;
    } catch (const std::invalid_argument&) {
    }
    if (zplus::ir::isValidOpcode(Opcode::Invalid) ||
        zplus::ir::opcodeFromString("not_an_opcode")) {
        std::cerr << "invalid opcode handling failed\n";
        return false;
    }
    return true;
}

} // namespace

int main() {
    if (!opcodeMetadataAndMutationAreConsistent()) return 1;
    if (!validReturnIsAccepted()) {
        std::cerr << "valid typed return was rejected\n";
        return 1;
    }
    if (!invalidReturnIsRejected()) {
        std::cerr << "invalid return type was accepted\n";
        return 1;
    }
    if (!unreachableImplicitReturnIsAccepted()) {
        std::cerr << "unreachable implicit return was rejected\n";
        return 1;
    }
    if (!invalidCallIsRejected()) {
        std::cerr << "invalid call argument type was accepted\n";
        return 1;
    }
    if (!genericTypesUnifyAndSubstitute()) {
        std::cerr << "nested generic type substitution failed\n";
        return 1;
    }
    if (!builtinMetadataCoversInterpreterAliasesAndNativeAvailability()) {
        std::cerr << "builtin registry metadata is incomplete or inaccurate\n";
        return 1;
    }
    if (!invalidBranchTargetIsRejected()) {
        std::cerr << "invalid branch target was accepted\n";
        return 1;
    }
    if (!unknownOpcodeIsRejected()) {
        std::cerr << "unknown IR opcode was accepted\n";
        return 1;
    }
    if (!switchTargetsAreValidated()) {
        std::cerr << "invalid switch target was accepted\n";
        return 1;
    }
    if (!interruptMetadataIsValidated()) {
        std::cerr << "invalid interrupt metadata was accepted\n";
        return 1;
    }
    return 0;
}
