#include "IR.hpp"
#include "MemoryLayout.hpp"
#include "../NumericLiteral.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace zplus::ir {

namespace {


template <typename T, typename U>
const T* as(const U* node) {
    return dynamic_cast<const T*>(node);
}

bool isTerminator(const Instruction& instruction) {
    return isTerminatorOpcode(instruction.opcode());
}


bool blockTerminated(const BasicBlock* block) {
    if (!block || block->instructions.empty()) {
        return false;
    }

    return isTerminator(block->instructions.back());
}

zplus::semantic::Type irType(const zplus::ast::Type* type) {
    using zplus::semantic::Type;
    if (!type) return Type::unknown();
    switch (type->kind) {
        case zplus::ast::Type::Kind::Number: return Type::number();
        case zplus::ast::Type::Kind::String: return Type::string();
        case zplus::ast::Type::Kind::Character: return Type::character();
        case zplus::ast::Type::Kind::Boolean: return Type::boolean();
        case zplus::ast::Type::Kind::Void: return Type::voidType();
        case zplus::ast::Type::Kind::Custom: {
            std::vector<Type> arguments;
            arguments.reserve(type->arguments.size());
            for (const auto& argument : type->arguments) {
                arguments.push_back(argument
                    ? argument->resolvedType.value_or(irType(argument.get()))
                    : Type::unknown());
            }
            return Type::custom(type->name, std::move(arguments));
        }
        case zplus::ast::Type::Kind::Array:
            return type->fixedArrayLength
                ? Type::fixedArray(irType(type->elementType.get()),
                                   *type->fixedArrayLength)
                : Type::array(irType(type->elementType.get()));
        case zplus::ast::Type::Kind::Optional:
            return type->elementType
                ? Type::optional(irType(type->elementType.get()))
                : zplus::semantic::Type(
                    zplus::semantic::TypeKind::Optional);
        case zplus::ast::Type::Kind::Pointer:
            return Type::pointer(irType(type->elementType.get()));
        case zplus::ast::Type::Kind::Function: {
            std::vector<Type> parameters;
            parameters.reserve(type->parameters.size());
            for (const auto& parameter : type->parameters) {
                parameters.push_back(parameter
                    ? irType(parameter.get())
                    : Type::unknown());
            }
            const Type returnType = type->returnType
                ? irType(type->returnType.get())
                : Type::voidType();
            return Type::function(std::move(parameters), returnType);
        }
        default: return Type::unknown();
    }
}

zplus::semantic::Type resolvedType(
    const zplus::ast::Node& node,
    const zplus::ast::Type* syntax = nullptr
) {
    return node.resolvedType.value_or(irType(syntax));
}

bool containsTypeParameter(const zplus::semantic::Type& type) {
    using zplus::semantic::TypeKind;
    if (type.kind == TypeKind::TypeParameter) return true;
    if (type.elementType && containsTypeParameter(*type.elementType)) return true;
    if (type.returnType && containsTypeParameter(*type.returnType)) return true;
    for (const auto& argument : type.arguments) {
        if (containsTypeParameter(argument)) return true;
    }
    for (const auto& parameter : type.parameters) {
        if (containsTypeParameter(parameter)) return true;
    }
    return false;
}

std::string specializationKey(
    const std::string& baseName,
    const std::vector<zplus::semantic::Type>& arguments
) {
    std::string key = baseName;
    for (const auto& argument : arguments) {
        key += "|" + zplus::semantic::typeName(argument);
    }
    return key;
}

std::string specializationName(
    const std::string& baseName,
    const std::vector<zplus::semantic::Type>& arguments
) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string name = baseName + "$generic";
    for (const auto& argument : arguments) {
        const std::string encoded = zplus::semantic::typeName(argument);
        name += "$" + std::to_string(encoded.size()) + "_";
        for (const unsigned char character : encoded) {
            name.push_back(hex[character >> 4]);
            name.push_back(hex[character & 0x0f]);
        }
    }
    return name;
}

void specializeGenericModule(Module& module) {
    using zplus::semantic::Type;
    using zplus::semantic::TypeKind;
    using zplus::semantic::TypeSubstitution;

    struct ActiveSpecialization {
        std::string templateName;
        std::vector<Type> arguments;
    };

    std::unordered_map<std::string, std::string> functionSpecializations;
    std::unordered_map<std::string, std::string> structSpecializations;
    std::unordered_map<std::string, std::vector<ActiveSpecialization>> ancestry;

    const auto ensureSpecialization =
        [&](const Function& target, const std::vector<Type>& arguments,
            const std::vector<ActiveSpecialization>& parentAncestry) -> std::string {
        if (arguments.size() != target.genericParameters.size()) {
            throw std::runtime_error(
                "generic call to '" + target.name + "' has " +
                std::to_string(arguments.size()) + " type argument(s), expected " +
                std::to_string(target.genericParameters.size()));
        }
        for (const Type& argument : arguments) {
            if (argument.kind == TypeKind::Unknown ||
                containsTypeParameter(argument)) {
                throw std::runtime_error(
                    "generic call to '" + target.name +
                    "' has an unresolved type argument");
            }
        }

        const std::string key = specializationKey(target.name, arguments);
        if (const auto existing = functionSpecializations.find(key);
            existing != functionSpecializations.end()) {
            return existing->second;
        }

        for (const auto& active : parentAncestry) {
            bool sameArguments = active.arguments.size() == arguments.size();
            for (std::size_t index = 0;
                 sameArguments && index < arguments.size(); ++index) {
                sameArguments = zplus::semantic::typesEqual(
                    active.arguments[index], arguments[index]);
            }
            if (active.templateName == target.name && !sameArguments) {
                throw std::runtime_error(
                    "recursive generic specialization of '" + target.name +
                    "' expands its type arguments");
            }
        }

        const std::string generatedName =
            specializationName(target.name, arguments);
        functionSpecializations.emplace(key, generatedName);

        TypeSubstitution substitutions;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            substitutions.emplace(
                target.genericParameters[index].id, arguments[index]);
        }

        Function specialized = target;
        specialized.name = generatedName;
        specialized.genericParameters.clear();
        specialized.returnType =
            zplus::semantic::substitute(specialized.returnType, substitutions);
        for (auto& parameter : specialized.parameters) {
            parameter.type =
                zplus::semantic::substitute(parameter.type, substitutions);
        }
        for (auto& block : specialized.blocks) {
            for (auto& instruction : block.instructions) {
                instruction.resultType =
                    zplus::semantic::substitute(instruction.resultType, substitutions);
                for (Type& type : instruction.genericTypeArguments) {
                    type = zplus::semantic::substitute(type, substitutions);
                }
                for (auto& operand : instruction.operands) {
                    operand.type =
                        zplus::semantic::substitute(operand.type, substitutions);
                }
            }
        }

        auto specializedAncestry = parentAncestry;
        specializedAncestry.push_back({target.name, arguments});
        ancestry.emplace(generatedName, std::move(specializedAncestry));
        Function& appended = module.createFunction(generatedName);
        appended = std::move(specialized);

        return generatedName;
    };

    for (std::size_t functionIndex = 0;
         functionIndex < module.functions.size(); ++functionIndex) {
        Function& function = module.functions[functionIndex];
        if (!function.genericParameters.empty()) continue;
        const auto active = ancestry.find(function.name);
        const std::vector<ActiveSpecialization> emptyAncestry;
        const auto& activeAncestry = active == ancestry.end()
            ? emptyAncestry
            : active->second;

        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::StructNew &&
                    !instruction.operands.empty()) {
                    const std::string baseName = instruction.operands.front().name;
                    const StructType* target = module.findStructType(baseName);
                    if (target && !target->genericParameters.empty()) {
                        const auto arguments = instruction.genericTypeArguments;
                        if (arguments.size() != target->genericParameters.size()) {
                            throw std::runtime_error(
                                "generic construction of '" + baseName +
                                "' has an invalid number of type arguments");
                        }
                        for (const Type& argument : arguments) {
                            if (argument.kind == TypeKind::Unknown ||
                                containsTypeParameter(argument)) {
                                throw std::runtime_error(
                                    "generic construction of '" + baseName +
                                    "' has an unresolved type argument");
                            }
                        }

                        const std::string key =
                            specializationKey(baseName, arguments);
                        auto specialization = structSpecializations.find(key);
                        if (specialization == structSpecializations.end()) {
                            const std::string generatedName =
                                zplus::semantic::typeName(
                                    Type::custom(baseName, arguments));
                            TypeSubstitution substitutions;
                            for (std::size_t index = 0;
                                 index < arguments.size(); ++index) {
                                substitutions.emplace(
                                    target->genericParameters[index].id,
                                    arguments[index]);
                            }
                            StructType concrete = *target;
                            concrete.name = generatedName;
                            concrete.genericParameters.clear();
                            for (auto& field : concrete.fields) {
                                field.type = zplus::semantic::substitute(
                                    field.type, substitutions);
                            }
                            module.structTypes.push_back(std::move(concrete));
                            specialization = structSpecializations.emplace(
                                key, generatedName).first;
                        }
                        instruction.operands.front().name = specialization->second;
                        instruction.operands.front().type =
                            instruction.resultType;
                        instruction.genericTypeArguments.clear();
                    }
                }

                if (instruction.opcode() != Opcode::Call ||
                    instruction.operands.empty() ||
                    instruction.operands.front().kind != Value::Kind::Identifier) {
                    continue;
                }

                const std::string calleeName =
                    instruction.operands.front().name;
                const Function* target = module.findFunction(calleeName);
                if (!target || target->genericParameters.empty()) continue;

                std::vector<Type> arguments = instruction.genericTypeArguments;
                const std::string generatedName = ensureSpecialization(
                    *target, arguments, activeAncestry);
                instruction.operands.front().name = generatedName;
                instruction.genericTypeArguments.clear();
            }
        }
    }

    for (auto iterator = module.functions.begin();
         iterator != module.functions.end();) {
        if (!iterator->genericParameters.empty()) {
            iterator = module.functions.erase(iterator);
        } else {
            ++iterator;
        }
    }
    module.structTypes.erase(
        std::remove_if(module.structTypes.begin(), module.structTypes.end(),
                       [](const StructType& type) {
                           return !type.genericParameters.empty();
                       }),
        module.structTypes.end());

    std::unordered_map<const Function*, std::size_t> functionIndices;
    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        functionIndices.emplace(&module.functions[index], index);
    }
    for (auto& function : module.functions) {
        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                instruction.calleeFunctionIndex = kInvalidFunctionIndex;
                if (instruction.opcode() != Opcode::Call ||
                    instruction.operands.empty()) {
                    continue;
                }
                const Function* target =
                    module.findFunction(instruction.operands.front().name);
                if (target &&
                    !module.builtinRegistry.find(target->name)) {
                    instruction.calleeFunctionIndex = functionIndices.at(target);
                }
            }
        }
    }
}


Opcode binaryOpcode(zplus::TokenType type) {

    switch (type) {

        case zplus::TokenType::Plus:
            return Opcode::Add;

        case zplus::TokenType::Minus:
            return Opcode::Sub;

        case zplus::TokenType::Star:
            return Opcode::Mul;

        case zplus::TokenType::Slash:
            return Opcode::Div;

        case zplus::TokenType::Percent:
            return Opcode::Mod;

        case zplus::TokenType::EqualEqual:
            return Opcode::CmpEq;

        case zplus::TokenType::NotEqual:
            return Opcode::CmpNe;

        case zplus::TokenType::Less:
            return Opcode::CmpLt;

        case zplus::TokenType::LessEqual:
            return Opcode::CmpLe;

        case zplus::TokenType::Greater:
            return Opcode::CmpGt;

        case zplus::TokenType::GreaterEqual:
            return Opcode::CmpGe;

        case zplus::TokenType::AndAnd:
        case zplus::TokenType::And:
            return Opcode::And;

        case zplus::TokenType::OrOr:
        case zplus::TokenType::Or:
            return Opcode::Or;

        case zplus::TokenType::BitAnd:
            return Opcode::BitAnd;

        case zplus::TokenType::BitOr:
            return Opcode::BitOr;

        case zplus::TokenType::BitXor:
            return Opcode::BitXor;

        case zplus::TokenType::LeftShift:
            return Opcode::ShiftLeft;

        case zplus::TokenType::RightShift:
            return Opcode::ShiftRight;

        case zplus::TokenType::Is:
            return Opcode::Is;

        default:
            throw std::runtime_error(
                "unsupported binary operator"
            );
    }
}


Opcode assignmentOpcode(zplus::TokenType type) {

    switch (type) {

        case zplus::TokenType::Equal:
            return Opcode::Store;

        case zplus::TokenType::PlusEqual:
            return Opcode::AddAssign;

        case zplus::TokenType::MinusEqual:
            return Opcode::SubAssign;

        case zplus::TokenType::StarEqual:
            return Opcode::MulAssign;

        case zplus::TokenType::SlashEqual:
            return Opcode::DivAssign;

        case zplus::TokenType::PercentEqual:
            return Opcode::ModAssign;

        case zplus::TokenType::AndEqual:
            return Opcode::AndAssign;

        case zplus::TokenType::OrEqual:
            return Opcode::OrAssign;

        case zplus::TokenType::XorEqual:
            return Opcode::XorAssign;

        case zplus::TokenType::LeftShiftEqual:
            return Opcode::ShiftLeftAssign;

        case zplus::TokenType::RightShiftEqual:
            return Opcode::ShiftRightAssign;

        default:
            throw std::runtime_error(
                "unsupported assignment operator"
            );
    }
}

void assignRuntimeSlots(Module& module) {
    std::unordered_map<std::string, std::size_t> globalSlots;
    for (const auto& name : module.globalVariables) {
        globalSlots.try_emplace(name, globalSlots.size());
    }
    module.runtimeGlobalSlotCount = globalSlots.size();

    for (auto& currentFunction : module.functions) {
        std::unordered_map<std::string, std::size_t> localSlots;
        auto addLocal = [&localSlots](const std::string& name) {
            if (!name.empty()) {
                localSlots.try_emplace(name, localSlots.size());
            }
        };

        for (auto& parameter : currentFunction.parameters) {
            addLocal(parameter.name);
        }
        for (auto& block : currentFunction.blocks) {
            for (auto& instruction : block.instructions) {
                addLocal(instruction.result);
                if (instruction.opcode() == Opcode::Alloc &&
                    !instruction.operands.empty() &&
                    !globalSlots.contains(instruction.operands[0].name)) {
                    addLocal(instruction.operands[0].name);
                }
            }
        }
        currentFunction.runtimeSlotCount = localSlots.size();

        for (auto& parameter : currentFunction.parameters) {
            const auto slot = localSlots.find(parameter.name);
            if (slot != localSlots.end()) {
                parameter.runtimeSlot = slot->second;
            }
        }
        for (auto& block : currentFunction.blocks) {
            for (auto& instruction : block.instructions) {
                if (const auto result = localSlots.find(instruction.result);
                    result != localSlots.end()) {
                    instruction.resultSlot = result->second;
                }

                for (auto& operand : instruction.operands) {
                    if (const auto local = localSlots.find(operand.name);
                        local != localSlots.end()) {
                        operand.runtimeSlot = local->second;
                    } else if (const auto global = globalSlots.find(operand.name);
                               global != globalSlots.end()) {
                        operand.runtimeSlot = global->second;
                        operand.globalSlot = true;
                    }
                }
            }
        }
    }

    std::unordered_map<const Function*, std::size_t> functionIndices;
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        functionIndices.emplace(&module.functions[i], i);
    }

    for (auto& callerFunction : module.functions) {
        for (auto& block : callerFunction.blocks) {
            for (auto& instruction : block.instructions) {
                if (instruction.opcode() != Opcode::Call ||
                    instruction.operands.empty()) {
                    continue;
                }

                const Value& callee = instruction.operands.front();
                if (callee.kind != Value::Kind::Identifier ||
                    callee.runtimeSlot != kInvalidRuntimeSlot) {
                    continue;
                }

                const Function* target = module.findFunction(callee.name);
                if (target &&
                    !module.builtinRegistry.find(target->name)) {
                    instruction.calleeFunctionIndex = functionIndices.at(target);
                }
            }
        }
    }
}

} // namespace


Module IRBuilder::build(
    const zplus::ast::Program& program
) const {
    return build(program, zplus::semantic::BuiltinRegistry{});
}

Module IRBuilder::build(
    const zplus::ast::Program& program,
    const zplus::semantic::BuiltinRegistry& builtinRegistry
) const {

    temporaryCounter_ = 0;
    labelCounter_ = 0;
    defaultFunctionCounter_ = 0;

    breakTargets_.clear();
    continueTargets_.clear();
    breakScopeDepths_.clear();
    loopScopeDepths_.clear();
    deferScopeDepth_ = 0;
    deferScopeIds_.clear();

    Module module;
    module.name = "main";
    module.builtinRegistry = builtinRegistry;

    buildProgram(
        program,
        module
    );
    specializeGenericModule(module);
    assignRuntimeSlots(module);

    return module;
}


void IRBuilder::buildProgram(
    const zplus::ast::Program& program,
    Module& module
) const {

    const auto isSourceBuiltin = [&module](const std::string& name) {
        return module.builtinRegistry.find(name) != nullptr;
    };
    std::vector<const zplus::ast::VariableDeclaration*> moduleVariables;
    std::unordered_map<std::string, std::size_t> functionNameCounts;
    std::unordered_map<std::string, std::size_t> variableNameCounts;
    std::unordered_map<std::string, std::size_t> structNameCounts;
    std::unordered_map<std::string, std::size_t> classNameCounts;
    for (const auto& statement : program.statements) {
        if (const auto* function = statement
                ? as<zplus::ast::FunctionDeclaration>(statement.get())
                : nullptr;
            function && !function->moduleName.empty()) {
            ++functionNameCounts[function->name];
            module.functionAliases[function->moduleName + "." + function->name] =
                function->internalName;
        }
        if (const auto* variable = statement
                ? as<zplus::ast::VariableDeclaration>(statement.get())
                : nullptr;
            variable && !variable->moduleName.empty()) {
            ++variableNameCounts[variable->name];
            module.variableAliases[variable->moduleName + "." + variable->name] =
                variable->bindingName.empty()
                    ? (variable->internalName.empty()
                           ? variable->name
                           : variable->internalName)
                    : variable->bindingName;
        }
        if (const auto* structure = statement
                ? as<zplus::ast::StructDeclaration>(statement.get())
                : nullptr;
            structure && !structure->moduleName.empty()) {
            ++structNameCounts[structure->name];
        }
        if (const auto* klass = statement
                ? as<zplus::ast::ClassDeclaration>(statement.get())
                : nullptr;
            klass && !klass->moduleName.empty()) {
            ++classNameCounts[klass->name];
        }
    }
    for (const auto& statement : program.statements) {
        if (const auto* function = statement
                ? as<zplus::ast::FunctionDeclaration>(statement.get())
                : nullptr;
            function && !function->moduleName.empty()) {
            if (functionNameCounts[function->name] == 1 &&
                !isSourceBuiltin(function->name)) {
                module.functionAliases[function->name] = function->internalName;
            }
        }
        if (const auto* variable = statement
                ? as<zplus::ast::VariableDeclaration>(statement.get())
                : nullptr;
            variable && !variable->moduleName.empty() &&
            variableNameCounts[variable->name] == 1) {
            module.variableAliases[variable->name] = variable->bindingName.empty()
                ? (variable->internalName.empty()
                       ? variable->name
                       : variable->internalName)
                : variable->bindingName;
        }
        if (const auto* structure = statement
                ? as<zplus::ast::StructDeclaration>(statement.get())
                : nullptr;
            structure && !structure->moduleName.empty()) {
            const std::string canonical =
                structure->moduleName + "::" + structure->name;
            module.structAliases[structure->moduleName + "." + structure->name] =
                canonical;
            if (structNameCounts[structure->name] == 1) {
                module.structAliases[structure->name] = canonical;
            }
        }
        if (const auto* klass = statement
                ? as<zplus::ast::ClassDeclaration>(statement.get())
                : nullptr;
            klass && !klass->moduleName.empty()) {
            const std::string canonical =
                klass->moduleName + "::" + klass->name;
            module.structAliases[klass->moduleName + "." + klass->name] =
                canonical;
            if (classNameCounts[klass->name] == 1) {
                module.structAliases[klass->name] = canonical;
            }
        }
    }

    std::function<void(const zplus::ast::Statement&)> prepareNamespaceFunctions;
    prepareNamespaceFunctions = [&](const zplus::ast::Statement& statement) {
        const zplus::ast::Statement* declaration = &statement;
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }
        if (const auto* function =
                declaration
                    ? as<zplus::ast::FunctionDeclaration>(declaration)
                    : nullptr) {
            prepareFunction(*function, module);
        } else if (const auto* namespaceNode =
                       declaration
                           ? as<zplus::ast::NamespaceDeclaration>(declaration)
                           : nullptr) {
            for (const auto& child : namespaceNode->body) {
                if (child) prepareNamespaceFunctions(*child);
            }
        }
    };

    for (const auto& statement : program.statements) {
        const zplus::ast::Statement* declaration =
            statement.get();
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }
        if (const auto* function =
                declaration
                    ? as<zplus::ast::FunctionDeclaration>(declaration)
                    : nullptr) {
            prepareFunction(*function, module);
        }
        if (const auto* structure =
                declaration
                    ? as<zplus::ast::StructDeclaration>(declaration)
                    : nullptr) {
            buildStruct(*structure, module);
        }
        if (const auto* klass =
                declaration
                    ? as<zplus::ast::ClassDeclaration>(declaration)
                    : nullptr) {
            buildClass(*klass, module);
        }
        if (const auto* enumeration =
                declaration
                    ? as<zplus::ast::EnumDeclaration>(declaration)
                    : nullptr) {
            buildEnum(*enumeration, module);
        }

        if (const auto* start =
                declaration
                    ? as<zplus::ast::StartStatement>(declaration)
                    : nullptr) {
            for (const auto& child : start->body) {
                const zplus::ast::Statement* nested = child.get();
                while (const auto* exported =
                           nested
                               ? as<zplus::ast::ExportDeclaration>(nested)
                               : nullptr) {
                    nested = exported->declaration.get();
                }
                if (const auto* function =
                        nested
                            ? as<zplus::ast::FunctionDeclaration>(nested)
                            : nullptr) {
                    prepareFunction(*function, module);
                } else if (const auto* variable =
                               nested
                                   ? as<zplus::ast::VariableDeclaration>(nested)
                                   : nullptr) {
                    const std::string variableName =
                        variable->bindingName.empty()
                            ? (variable->internalName.empty()
                                   ? variable->name
                                   : variable->internalName)
                            : variable->bindingName;
                    module.globalVariables.push_back(variableName);
                    module.globalVariableMetadata.push_back({
                        variableName,
                        variable->externalName.empty()
                            ? variable->name
                            : variable->externalName,
                        variable->sectionName,
                        variable->alignment,
                        variable->isExtern,
                        variable->isReadOnly || variable->isConst,
                        variable->isPublic
                    });
                } else if (const auto* nestedStruct =
                               nested
                                   ? as<zplus::ast::StructDeclaration>(nested)
                                   : nullptr) {
                    buildStruct(*nestedStruct, module);
                } else if (const auto* enumeration =
                               nested
                                   ? as<zplus::ast::EnumDeclaration>(nested)
                                   : nullptr) {
                    buildEnum(*enumeration, module);
                } else if (const auto* klass =
                               nested
                                   ? as<zplus::ast::ClassDeclaration>(nested)
                                   : nullptr) {
                    buildClass(*klass, module);
                } else if (nested &&
                           as<zplus::ast::NamespaceDeclaration>(nested)) {
                    prepareNamespaceFunctions(*nested);
                }
            }
        } else if (declaration &&
                   as<zplus::ast::NamespaceDeclaration>(declaration)) {
            prepareNamespaceFunctions(*declaration);
        }
    }

    Function& main =
        module.createFunction(kTopLevelEntryName);
    main.location = program.location;

    BasicBlock& entry =
        main.createBlock("entry");

    BasicBlock* currentBlock =
        &entry;
    const std::string topLevelScope = nextLabel("scope");
    Instruction topLevelScopePush{Opcode::ScopePush};
    topLevelScopePush.scopeId = topLevelScope;
    topLevelScopePush.scopeDepth = deferScopeIds_.size();
    currentBlock->emit(std::move(topLevelScopePush));
    deferScopeIds_.push_back(topLevelScope);
    ++deferScopeDepth_;

    for (const auto& statement :
         program.statements) {

        if (!statement) {
            continue;
        }

        const zplus::ast::Statement* declaration = statement.get();
        while (const auto* exported =
                   as<zplus::ast::ExportDeclaration>(declaration)) {
            declaration = exported->declaration.get();
            if (!declaration) break;
        }

        if (const auto* variable =
                as<zplus::ast::VariableDeclaration>(declaration)) {
            moduleVariables.push_back(variable);
            const std::string variableName =
                variable->bindingName.empty()
                    ? (variable->internalName.empty()
                           ? variable->name
                           : variable->internalName)
                    : variable->bindingName;
            module.globalVariables.push_back(variableName);
            module.globalVariableMetadata.push_back({
                variableName,
                variable->externalName.empty()
                    ? variable->name
                    : variable->externalName,
                variable->sectionName,
                variable->alignment,
                variable->isExtern,
                variable->isReadOnly || variable->isConst,
                variable->isPublic
            });
            continue;
        }

        if (const auto* function =
                as<zplus::ast::FunctionDeclaration>(
                    statement.get())) {

            buildFunction(
                *function,
                module
            );

            continue;
        }

        buildStatement(
            *statement,
            module,
            main,
            currentBlock
        );

        if (!currentBlock) {
            break;
        }

        if (blockTerminated(currentBlock)) {
            break;
        }
    }

    if (
        currentBlock &&
        !blockTerminated(currentBlock)
    ) {

        Instruction topLevelScopePop{Opcode::ScopePop};
        topLevelScopePop.scopeId = topLevelScope;
        currentBlock->emit(std::move(topLevelScopePop));
        currentBlock->emit(
            Instruction{Opcode::Ret}
        );
    }
    deferScopeIds_.pop_back();
    --deferScopeDepth_;

    if (!moduleVariables.empty()) {
        Function& initializer =
            module.createFunction(kModuleInitializerName);
        BasicBlock& initializerEntry =
            initializer.createBlock("entry");
        BasicBlock* initializerBlock = &initializerEntry;

        for (const auto* variable : moduleVariables) {
            buildVariable(
                *variable,
                module,
                initializer,
                initializerBlock
            );
        }

        if (initializerBlock && !blockTerminated(initializerBlock)) {
            initializerBlock->emit(Instruction{Opcode::Ret});
        }
    }
}


void IRBuilder::buildStatement(
    const zplus::ast::Statement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!currentBlock) {
        return;
    }

    if (blockTerminated(currentBlock)) {
        return;
    }

    if (const auto* node =
            as<zplus::ast::BlockStatement>(&statement)) {
        buildScopedStatements(node->statements, module, function, currentBlock);
        return;
    }

    if (const auto* node =
            as<zplus::ast::StartStatement>(
                &statement)) {

        buildStart(
            *node,
            module,
            function
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::VariableDeclaration>(
                &statement)) {

        buildVariable(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::ExpressionStatement>(
                &statement)) {

        buildExpressionStatement(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::ReturnStatement>(
                &statement)) {

        buildReturn(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }

    if (const auto* node = as<zplus::ast::ThrowStatement>(&statement)) {
        buildThrow(*node, module, function, currentBlock);
        return;
    }

    if (const auto* node = as<zplus::ast::TryStatement>(&statement)) {
        buildTry(*node, module, function, currentBlock);
        return;
    }

    if (const auto* node = as<zplus::ast::DeferStatement>(&statement)) {
        buildDefer(*node, module, function, currentBlock);
        return;
    }


    if (const auto* node =
            as<zplus::ast::IfStatement>(
                &statement)) {

        buildIf(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::WhileStatement>(
                &statement)) {

        buildWhile(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::RepeatStatement>(
                &statement)) {

        buildRepeat(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::ForStatement>(
                &statement)) {

        buildFor(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::BreakStatement>(
                &statement)) {

        buildBreak(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::ContinueStatement>(
                &statement)) {

        buildContinue(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::FunctionDeclaration>(
                &statement)) {

        buildFunction(
            *node,
            module
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::SwitchStatement>(
                &statement)) {

        buildSwitch(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::StructDeclaration>(
                &statement)) {

        buildStruct(
            *node,
            module
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::ClassDeclaration>(
                &statement)) {

        buildClass(
            *node,
            module
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::EnumDeclaration>(
                &statement)) {

        buildEnum(
            *node,
            module
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::NamespaceDeclaration>(
                &statement)) {

        buildNamespace(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    if (const auto* node =
            as<zplus::ast::ImportDeclaration>(
                &statement)) {

        buildImport(
            *node,
            module
        );

        return;
    }

    if (as<zplus::ast::UseDeclaration>(&statement)) {
        throw std::runtime_error("'use' statement was not resolved before IR generation");
    }


    if (const auto* node =
            as<zplus::ast::ExportDeclaration>(
                &statement)) {

        buildExport(
            *node,
            module,
            function,
            currentBlock
        );

        return;
    }


    throw std::runtime_error(
        "unsupported Z+ AST statement"
    );
}


void IRBuilder::buildStart(
    const zplus::ast::StartStatement& statement,
    Module& module,
    Function& function
) const {

    BasicBlock* block =
        function.entryBlock();

    if (!block) {
        return;
    }

    buildScopedStatements(statement.body, module, function, block);
}


void IRBuilder::buildVariable(
    const zplus::ast::VariableDeclaration& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!currentBlock) {
        return;
    }

    if (statement.name.empty()) {
        throw std::runtime_error(
            "variable declaration has an empty name"
        );
    }

    const std::string variableName = !statement.bindingName.empty()
        ? statement.bindingName
        : (statement.internalName.empty()
               ? statement.name
               : statement.internalName);
    Value target{variableName, Value::Kind::Identifier};
    target.type = resolvedType(statement, statement.type.get());
    currentBlock->emit(Instruction{Opcode::Alloc, {}, {target}});

    if (statement.initializer) {

        Value value =
            buildExpression(
                *statement.initializer,
                module,
                function,
                currentBlock
            );

        if (!currentBlock) {
            throw std::runtime_error(
                "initializer lost its basic block"
            );
        }

        currentBlock->emit(
            Instruction{
                Opcode::Store,
                {},
                {
                    target,
                    value
                }
            }
        );
    } else if (target.type.kind == zplus::semantic::TypeKind::Custom) {
        const StructType* structure = module.findStructType(target.type.name);
        if (structure && std::all_of(
                structure->fields.begin(), structure->fields.end(),
                [](const StructField& field) { return field.hasDefault; })) {
            if (structure->nativeLayout) {
                std::vector<Value> defaults;
                defaults.reserve(structure->fields.size());
                for (const StructField& field : structure->fields) {
                    defaults.push_back(field.defaultValue);
                }
                Value value = buildNativeStructValue(
                    *structure, target.type, defaults, module,
                    currentBlock, statement.location);
                currentBlock->emit(Instruction{
                    Opcode::Store, {}, {target, value}});
                return;
            }
            Instruction instruction{Opcode::StructNew, nextTemporary()};
            instruction.resultType = target.type;
            instruction.genericTypeArguments = target.type.arguments;
            Value structType{structure->name};
            structType.type = target.type;
            instruction.operands.push_back(std::move(structType));
            for (const StructField& field : structure->fields) {
                instruction.operands.push_back(field.defaultValue);
            }
            const Value value{instruction.result};
            currentBlock->emit(std::move(instruction));
            currentBlock->emit(Instruction{Opcode::Store, {}, {target, value}});
        }
    }

    if (statement.isConst) {

        currentBlock->emit(
            Instruction{
                Opcode::Freeze,
                {},
                {
                    Value{statement.name}
                }
            }
        );
    }
}


void IRBuilder::buildExpressionStatement(
    const zplus::ast::ExpressionStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !statement.expression ||
        !currentBlock
    ) {
        return;
    }

    buildExpression(
        *statement.expression,
        module,
        function,
        currentBlock
    );
}


void IRBuilder::buildReturn(
    const zplus::ast::ReturnStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!currentBlock) {
        return;
    }

    Value value;
    if (
        statement.hasValue &&
        statement.value
    ) {

        value = buildExpression(
            *statement.value,
            module,
            function,
            currentBlock
        );

        if (!currentBlock) {
            throw std::runtime_error(
                "return expression lost its basic block"
            );
        }
    }

    for (auto scope = deferScopeIds_.rbegin();
         scope != deferScopeIds_.rend(); ++scope) {
        Instruction scopePop{Opcode::ScopePop};
        scopePop.scopeId = *scope;
        currentBlock->emit(std::move(scopePop));
    }

    if (statement.hasValue && statement.value) {
        currentBlock->emit(
            Instruction{
                Opcode::Ret,
                {},
                {value}
            }
        );

    } else {

        currentBlock->emit(
            Instruction{Opcode::Ret}
        );
    }
}

void IRBuilder::buildThrow(
    const zplus::ast::ThrowStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    if (!currentBlock || !statement.value) return;
    Value value = buildExpression(
        *statement.value, module, function, currentBlock);
    if (!currentBlock) {
        throw std::runtime_error("throw expression lost its basic block");
    }
    Instruction instruction{Opcode::Throw, {}, {value}};
    instruction.location = statement.location;
    currentBlock->emit(std::move(instruction));
}

void IRBuilder::buildTry(
    const zplus::ast::TryStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    if (!currentBlock) return;

    BasicBlock& tryBlock = createBlock(function, "try_body");
    BasicBlock& catchBlock = createBlock(function, "catch");
    BasicBlock& mergeBlock = createBlock(function, "try_merge");
    const std::string catchName = statement.catchBindingName.empty()
        ? statement.catchName
        : statement.catchBindingName;
    const auto branchTo = [](BasicBlock& from, const std::string& label) {
        from.emit(Instruction{Opcode::Branch, {}, {Value{label, Value::Kind::Identifier}}});
    };

    branchTo(*currentBlock, tryBlock.label);
    currentBlock = &tryBlock;
    currentLocation_ = statement.location;
    currentBlock->emit(Instruction{
        Opcode::Alloc, {}, {Value{catchName, Value::Kind::Identifier}}});
    Instruction begin{Opcode::TryPush, {}, {
        Value{catchBlock.label, Value::Kind::Identifier},
        Value{catchName, Value::Kind::Identifier}
    }};
    begin.location = statement.location;
    begin.handlerScopeDepth = deferScopeIds_.size();
    currentBlock->emit(std::move(begin));
    buildScopedStatements(statement.tryBody, module, function, currentBlock);
    if (currentBlock && !blockTerminated(currentBlock)) {
        currentBlock->emit(Instruction{
            Opcode::TryPop, {}, {Value{catchBlock.label, Value::Kind::Identifier}}});
        branchTo(*currentBlock, mergeBlock.label);
    }

    currentBlock = &catchBlock;
    buildScopedStatements(statement.catchBody, module, function, currentBlock);
    if (currentBlock && !blockTerminated(currentBlock)) {
        branchTo(*currentBlock, mergeBlock.label);
    }
    currentBlock = &mergeBlock;
}

void IRBuilder::buildDefer(
    const zplus::ast::DeferStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    if (!currentBlock) return;
    for (const auto& deferredStatement : statement.body) {
        const auto* expressionStatement = deferredStatement
            ? as<zplus::ast::ExpressionStatement>(deferredStatement.get())
            : nullptr;
        const auto* call = expressionStatement && expressionStatement->expression
            ? as<zplus::ast::CallExpression>(expressionStatement->expression.get())
            : nullptr;
        if (!call || !call->callee) {
            throw std::runtime_error(
                "defer accepts only direct named function-call statements");
        }

        Value callee;
        if (const auto* identifier =
                as<zplus::ast::Identifier>(call->callee.get())) {
            const std::string resolved =
                identifier->bindingName.empty()
                    ? identifier->name
                    : identifier->bindingName;
            const std::string functionName = module.resolveFunction(resolved);
            if (module.findFunction(functionName)) {
                callee = Value{functionName, Value::Kind::Identifier};
            } else {
                callee = buildExpression(
                    *call->callee, module, function, currentBlock);
            }
        } else {
            callee = buildExpression(*call->callee, module, function, currentBlock);
        }
        if (!currentBlock) {
            throw std::runtime_error("deferred call lost its basic block");
        }

        std::vector<Value> operands;
        operands.reserve(call->arguments.size() + 1);
        operands.push_back(std::move(callee));
        for (const auto& argument : call->arguments) {
            if (!argument) {
                throw std::runtime_error("deferred call has a missing argument");
            }
            operands.push_back(
                buildExpression(*argument, module, function, currentBlock));
            if (!currentBlock) {
                throw std::runtime_error("deferred argument lost its basic block");
            }
        }
        Instruction instruction{Opcode::DeferPush, {}, std::move(operands)};
        instruction.location = deferredStatement->location;
        if (deferScopeIds_.empty()) {
            throw std::runtime_error("defer has no enclosing scope");
        }
        instruction.scopeId = deferScopeIds_.back();
        instruction.siteId = nextLabel("defer");
        currentBlock->emit(std::move(instruction));
    }
}

void IRBuilder::buildScopedStatements(
    const std::vector<zplus::ast::Stmt>& statements,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    if (!currentBlock) return;
    const std::string scopeId = nextLabel("scope");
    Instruction scopePush{Opcode::ScopePush};
    scopePush.scopeId = scopeId;
    scopePush.scopeDepth = deferScopeIds_.size();
    currentBlock->emit(std::move(scopePush));
    deferScopeIds_.push_back(scopeId);
    ++deferScopeDepth_;
    for (const auto& child : statements) {
        if (!child || !currentBlock) continue;
        buildStatement(*child, module, function, currentBlock);
        if (!currentBlock || blockTerminated(currentBlock)) break;
    }
    if (currentBlock && !blockTerminated(currentBlock)) {
        Instruction scopePop{Opcode::ScopePop};
        scopePop.scopeId = scopeId;
        currentBlock->emit(std::move(scopePop));
    }
    deferScopeIds_.pop_back();
    --deferScopeDepth_;
}


void IRBuilder::buildIf(
    const zplus::ast::IfStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !currentBlock ||
        !statement.condition
    ) {
        return;
    }

    Value condition =
        buildExpression(
            *statement.condition,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "if condition lost its basic block"
        );
    }

    BasicBlock& thenBlock =
        createBlock(
            function,
            "if.then"
        );

    BasicBlock& endBlock =
        createBlock(
            function,
            "if.end"
        );

    BasicBlock* elseBlock = nullptr;

    if (statement.hasElse) {

        elseBlock =
            &createBlock(
                function,
                "if.else"
            );
    }

    currentBlock->emit(
        Instruction{
            Opcode::ConditionalBranch,
            {},
            {
                condition,
                Value{thenBlock.label},
                Value{
                    statement.hasElse
                        ? elseBlock->label
                        : endBlock.label
                }
            }
        }
    );


    BasicBlock* thenCurrent = &thenBlock;
    buildScopedStatements(
        statement.thenBody, module, function, thenCurrent);

    if (
        thenCurrent &&
        !blockTerminated(thenCurrent)
    ) {

        thenCurrent->emit(
            Instruction{
                Opcode::Branch,
                {},
                {
                    Value{endBlock.label}
                }
            }
        );
    }


    if (elseBlock) {

        BasicBlock* elseCurrent = elseBlock;
        buildScopedStatements(
            statement.elseBody, module, function, elseCurrent);

        if (
            elseCurrent &&
            !blockTerminated(elseCurrent)
        ) {

            elseCurrent->emit(
                Instruction{
                    Opcode::Branch,
                    {},
                    {
                        Value{endBlock.label}
                    }
                }
            );
        }
    }

    currentBlock =
        &endBlock;
}


void IRBuilder::buildWhile(
    const zplus::ast::WhileStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !currentBlock ||
        !statement.condition
    ) {
        return;
    }

    BasicBlock& conditionBlock =
        createBlock(
            function,
            "while.cond"
        );

    BasicBlock& bodyBlock =
        createBlock(
            function,
            "while.body"
        );

    BasicBlock& endBlock =
        createBlock(
            function,
            "while.end"
        );

    currentBlock->emit(
        Instruction{
            Opcode::Branch,
            {},
            {
                Value{conditionBlock.label}
            }
        }
    );


    BasicBlock* conditionCurrent =
        &conditionBlock;

    Value condition =
        buildExpression(
            *statement.condition,
            module,
            function,
            conditionCurrent
        );

    if (!conditionCurrent) {
        throw std::runtime_error(
            "while condition lost its basic block"
        );
    }

    const auto* literalCondition =
        dynamic_cast<const zplus::ast::Literal*>(statement.condition.get());
    const bool conditionIsConstantTrue =
        literalCondition &&
        literalCondition->kind == zplus::ast::Literal::Kind::Boolean &&
        literalCondition->value == "true";
    if (conditionIsConstantTrue) {
        conditionCurrent->emit(
            Instruction{Opcode::Branch, {}, {Value{bodyBlock.label}}});
    } else {
        conditionCurrent->emit(
            Instruction{
                Opcode::ConditionalBranch,
                {},
                {
                    condition,
                    Value{bodyBlock.label},
                    Value{endBlock.label}
                }
            });
    }


    breakTargets_.push_back(
        endBlock.label
    );
    breakScopeDepths_.push_back(deferScopeDepth_);
    loopScopeDepths_.push_back(deferScopeDepth_);

    continueTargets_.push_back(
        conditionBlock.label
    );


    BasicBlock* bodyCurrent = &bodyBlock;
    buildScopedStatements(statement.body, module, function, bodyCurrent);

    if (
        bodyCurrent &&
        !blockTerminated(bodyCurrent)
    ) {

        bodyCurrent->emit(
            Instruction{
                Opcode::Branch,
                {},
                {
                    Value{conditionBlock.label}
                }
            }
        );
    }


    breakTargets_.pop_back();
    continueTargets_.pop_back();
    loopScopeDepths_.pop_back();
    breakScopeDepths_.pop_back();

    const bool bodyReturns =
        bodyCurrent &&
        !bodyCurrent->instructions.empty() &&
        bodyCurrent->instructions.back().opcode() == Opcode::Ret;
    if (conditionIsConstantTrue && bodyReturns) {
        currentBlock = nullptr;
    } else {
        currentBlock = &endBlock;
    }
}


void IRBuilder::buildRepeat(
    const zplus::ast::RepeatStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    // Repeat counts become a counter loop; the count is not unrolled.
    if (
        !currentBlock ||
        !statement.count
    ) {
        return;
    }

    Value count =
        buildExpression(
            *statement.count,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "repeat count lost its basic block"
        );
    }


    const std::string counter =
        nextTemporary();

    Instruction counterMove{Opcode::Move, counter, {count}};
    counterMove.resultType = zplus::semantic::Type::number();
    currentBlock->emit(std::move(counterMove));


    BasicBlock& conditionBlock =
        createBlock(
            function,
            "repeat.cond"
        );

    BasicBlock& bodyBlock =
        createBlock(
            function,
            "repeat.body"
        );

    BasicBlock& endBlock =
        createBlock(
            function,
            "repeat.end"
        );


    currentBlock->emit(
        Instruction{
            Opcode::Branch,
            {},
            {
                Value{conditionBlock.label}
            }
        }
    );


    const std::string comparison =
        nextTemporary();

    Value counterValue{counter};
    counterValue.type = zplus::semantic::Type::number();
    Value zero{"0", Value::Kind::Number};
    zero.type = zplus::semantic::Type::number();
    Instruction comparisonInstruction{
        Opcode::CmpGt, comparison, {counterValue, zero}};
    comparisonInstruction.resultType = zplus::semantic::Type::boolean();
    conditionBlock.emit(std::move(comparisonInstruction));

    conditionBlock.emit(
        Instruction{
            Opcode::ConditionalBranch,
            {},
            {
                Value{comparison},
                Value{bodyBlock.label},
                Value{endBlock.label}
            }
        }
    );


    breakTargets_.push_back(
        endBlock.label
    );
    breakScopeDepths_.push_back(deferScopeDepth_);
    loopScopeDepths_.push_back(deferScopeDepth_);

    continueTargets_.push_back(
        conditionBlock.label
    );


    BasicBlock* bodyCurrent = &bodyBlock;
    buildScopedStatements(statement.body, module, function, bodyCurrent);


    if (
        bodyCurrent &&
        !blockTerminated(bodyCurrent)
    ) {

        bodyCurrent->emit(
            Instruction{
                Opcode::Dec,
                {},
                {
                    Value{counter}
                }
            }
        );

        bodyCurrent->emit(
            Instruction{
                Opcode::Branch,
                {},
                {
                    Value{conditionBlock.label}
                }
            }
        );
    }


    breakTargets_.pop_back();
    continueTargets_.pop_back();
    loopScopeDepths_.pop_back();
    breakScopeDepths_.pop_back();

    currentBlock =
        &endBlock;
}


void IRBuilder::buildFor(
    const zplus::ast::ForStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!currentBlock) {
        return;
    }


    if (statement.initializer) {

        buildStatement(
            *statement.initializer,
            module,
            function,
            currentBlock
        );

        if (!currentBlock) {
            return;
        }
    }


    BasicBlock& conditionBlock =
        createBlock(
            function,
            "for.cond"
        );

    BasicBlock& bodyBlock =
        createBlock(
            function,
            "for.body"
        );

    BasicBlock& incrementBlock =
        createBlock(
            function,
            "for.inc"
        );

    BasicBlock& endBlock =
        createBlock(
            function,
            "for.end"
        );


    currentBlock->emit(
        Instruction{
            Opcode::Branch,
            {},
            {
                Value{conditionBlock.label}
            }
        }
    );


    BasicBlock* conditionCurrent =
        &conditionBlock;

    if (statement.condition) {

        Value condition =
            buildExpression(
                *statement.condition,
                module,
                function,
                conditionCurrent
            );

        if (!conditionCurrent) {
            throw std::runtime_error(
                "for condition lost its basic block"
            );
        }

        conditionCurrent->emit(
            Instruction{
                Opcode::ConditionalBranch,
                {},
                {
                    condition,
                    Value{bodyBlock.label},
                    Value{endBlock.label}
                }
            }
        );

    } else {

        conditionBlock.emit(
            Instruction{
                Opcode::Branch,
                {},
                {
                    Value{bodyBlock.label}
                }
            }
        );
    }


    breakTargets_.push_back(
        endBlock.label
    );
    breakScopeDepths_.push_back(deferScopeDepth_);
    loopScopeDepths_.push_back(deferScopeDepth_);

    continueTargets_.push_back(
        incrementBlock.label
    );


    BasicBlock* bodyCurrent = &bodyBlock;
    buildScopedStatements(statement.body, module, function, bodyCurrent);


    if (
        bodyCurrent &&
        !blockTerminated(bodyCurrent)
    ) {

        bodyCurrent->emit(
            Instruction{
                Opcode::Branch,
                {},
                {
                    Value{incrementBlock.label}
                }
            }
        );
    }


    BasicBlock* incrementCurrent =
        &incrementBlock;

    if (statement.increment) {

        buildExpression(
            *statement.increment,
            module,
            function,
            incrementCurrent
        );
    }

    if (
        incrementCurrent &&
        !blockTerminated(incrementCurrent)
    ) {

        incrementCurrent->emit(
            Instruction{
                Opcode::Branch,
                {},
                {
                    Value{conditionBlock.label}
                }
            }
        );
    }


    breakTargets_.pop_back();
    continueTargets_.pop_back();
    loopScopeDepths_.pop_back();
    breakScopeDepths_.pop_back();

    currentBlock =
        &endBlock;
}


void IRBuilder::buildBreak(
    const zplus::ast::BreakStatement&,
    Module&,
    Function&,
    BasicBlock*& currentBlock
) const {

    if (
        !currentBlock ||
        breakTargets_.empty()
    ) {
        return;
    }

    if (blockTerminated(currentBlock)) {
        return;
    }

    const std::size_t scopeDepth = breakScopeDepths_.empty()
        ? 0
        : breakScopeDepths_.back();
    for (std::size_t i = deferScopeIds_.size(); i > scopeDepth; --i) {
        Instruction scopePop{Opcode::ScopePop};
        scopePop.scopeId = deferScopeIds_[i - 1];
        currentBlock->emit(std::move(scopePop));
    }

    currentBlock->emit(
        Instruction{
            Opcode::Branch,
            {},
            {
                Value{
                    breakTargets_.back()
                }
            }
        }
    );
}


void IRBuilder::buildContinue(
    const zplus::ast::ContinueStatement&,
    Module&,
    Function&,
    BasicBlock*& currentBlock
) const {

    if (
        !currentBlock ||
        continueTargets_.empty()
    ) {
        return;
    }

    if (blockTerminated(currentBlock)) {
        return;
    }

    const std::size_t scopeDepth = loopScopeDepths_.empty()
        ? 0
        : loopScopeDepths_.back();
    for (std::size_t i = deferScopeIds_.size(); i > scopeDepth; --i) {
        Instruction scopePop{Opcode::ScopePop};
        scopePop.scopeId = deferScopeIds_[i - 1];
        currentBlock->emit(std::move(scopePop));
    }

    currentBlock->emit(
        Instruction{
            Opcode::Branch,
            {},
            {
                Value{
                    continueTargets_.back()
                }
            }
        }
    );
}


void IRBuilder::buildFunction(
    const zplus::ast::FunctionDeclaration& statement,
    Module& module
) const {

    if (statement.name.empty()) {
        throw std::runtime_error(
            "function declaration has an empty name"
        );
    }

    const std::string functionName = statement.internalName.empty()
        ? statement.name
        : statement.internalName;
    Function* functionPointer = module.findFunction(functionName);
    if (!functionPointer) {
        prepareFunction(statement, module);
        functionPointer = module.findFunction(functionName);
    }
    Function& function = *functionPointer;
    function.interruptVector = statement.interruptVector;
    function.externalName = statement.externalName;
    if (statement.callingConvention == "systemv") {
        function.callingConvention =
            zplus::semantic::CallingConvention::SystemVAMD64;
    } else if (statement.callingConvention == "microsoft") {
        function.callingConvention =
            zplus::semantic::CallingConvention::MicrosoftX64;
    } else {
        function.callingConvention =
            zplus::semantic::CallingConvention::Target;
    }
    if (!function.blocks.empty()) {
        return;
    }
    if (statement.body.empty() && !statement.isInterrupt) {
        function.external = true;
        return;
    }

    const std::size_t receiverOffset = statement.ownerClass.empty() ? 0 : 1;

    for (std::size_t i = 0; i < statement.parameters.size(); ++i) {
        const auto& parameter = statement.parameters[i];
        if (!parameter || !parameter->defaultValue) {
            continue;
        }

        Function* helperPointer =
            module.findFunction(
                function.parameters[i + receiverOffset].defaultFunction);
        if (!helperPointer || !helperPointer->blocks.empty()) {
            throw std::runtime_error(
                "default argument helper was not prepared correctly"
            );
        }
        Function& helper = *helperPointer;
        BasicBlock& helperEntry = helper.createBlock("entry");
        BasicBlock* helperBlock = &helperEntry;
        for (const auto& previous : helper.parameters) {
            helperBlock->emit(Instruction{Opcode::Param, {}, {Value{previous.name}}});
        }

        const Value defaultValue = buildExpression(
            *parameter->defaultValue,
            module,
            helper,
            helperBlock
        );
        if (!helperBlock || blockTerminated(helperBlock)) {
            throw std::runtime_error(
                "default argument expression did not produce a return value"
            );
        }
        helperBlock->emit(Instruction{Opcode::Ret, {}, {defaultValue}});
    }

    BasicBlock& entry = function.createBlock("entry");
    BasicBlock* currentBlock = &entry;

    if (receiverOffset != 0) {
        Value receiver{"this", Value::Kind::Identifier};
        receiver.type = zplus::semantic::Type::custom(statement.ownerClass);
        currentBlock->emit(
            Instruction{Opcode::Param, {}, {receiver}}
        );
    }

    for (const auto& parameter : statement.parameters) {
        if (!parameter) {
            continue;
        }
        Value argument{
            parameter->bindingName.empty()
                ? parameter->name
                : parameter->bindingName,
            Value::Kind::Identifier
        };
        argument.type = resolvedType(*parameter, parameter->type.get());
        currentBlock->emit(
            Instruction{
                Opcode::Param,
                {},
                {argument}
            }
        );
    }


    const std::size_t savedDeferDepth = deferScopeDepth_;
    std::vector<std::string> savedDeferScopeIds =
        std::move(deferScopeIds_);
    deferScopeDepth_ = 0;
    deferScopeIds_.clear();
    buildScopedStatements(statement.body, module, function, currentBlock);
    deferScopeDepth_ = savedDeferDepth;
    deferScopeIds_ = std::move(savedDeferScopeIds);


    if (
        currentBlock &&
        !blockTerminated(currentBlock)
    ) {

        currentBlock->emit(
            Instruction{Opcode::Ret}
        );
    }
}

void IRBuilder::prepareFunction(
    const zplus::ast::FunctionDeclaration& statement,
    Module& module
) const {
    if (statement.name.empty()) {
        throw std::runtime_error("function declaration has an empty name");
    }

    const std::string functionName = statement.internalName.empty()
        ? statement.name
        : statement.internalName;
    if (module.findFunction(functionName)) {
        throw std::runtime_error(
            "duplicate function '" + functionName + "'"
        );
    }

    Function& function = module.createFunction(functionName);
    function.location = statement.location;
    function.externalName = statement.externalName;
    function.isInterrupt = statement.isInterrupt;
    function.interruptVector = statement.interruptVector;
    const zplus::semantic::Type signature = resolvedType(statement);
    function.returnType = signature.kind == zplus::semantic::TypeKind::Function &&
            signature.returnType
        ? *signature.returnType
        : (statement.returnType
               ? irType(statement.returnType.get())
               : zplus::semantic::Type::voidType());
    function.genericParameters = signature.genericParameters;
    if (!statement.ownerClass.empty()) {
        std::vector<zplus::semantic::Type> receiverArguments;
        const std::string classParameterPrefix =
            statement.ownerClass + "$type$";
        for (const auto& parameter : signature.genericParameters) {
            if (parameter.id.starts_with(classParameterPrefix)) {
                receiverArguments.push_back(
                    zplus::semantic::Type::typeParameter(
                        parameter.id, parameter.name, parameter.constraints));
            }
        }
        function.parameters.emplace_back(
            "this", zplus::semantic::Type::custom(
                        statement.ownerClass, std::move(receiverArguments)));
    }
    function.requiredParameterCount =
        statement.ownerClass.empty() ? 0 : 1;
    for (const auto& parameter : statement.parameters) {
        if (!parameter) {
            continue;
        }
        function.parameters.emplace_back(
            parameter->bindingName.empty()
                ? parameter->name
                : parameter->bindingName,
            resolvedType(*parameter, parameter->type.get())
        );
        if (function.requiredParameterCount == function.parameters.size() - 1 &&
            !parameter->defaultValue) {
            ++function.requiredParameterCount;
        }
    }

    for (std::size_t i = 0; i < statement.parameters.size(); ++i) {
        const auto& parameter = statement.parameters[i];
        if (!parameter || !parameter->defaultValue) {
            continue;
        }

        const std::string helperName =
            "__zplus_default$" + std::to_string(defaultFunctionCounter_++);
        const std::size_t receiverOffset = statement.ownerClass.empty() ? 0 : 1;
        function.parameters[i + receiverOffset].defaultFunction = helperName;

        Function& helper = module.createFunction(helperName);
        helper.location = parameter->location;
        helper.returnType = resolvedType(*parameter, parameter->type.get());
        helper.genericParameters = signature.genericParameters;
        if (!statement.ownerClass.empty()) {
            helper.parameters.emplace_back(
                "this", zplus::semantic::Type::custom(statement.ownerClass));
        }
        for (std::size_t preceding = 0; preceding < i; ++preceding) {
            const auto& previous = statement.parameters[preceding];
            if (!previous) {
                continue;
            }
            helper.parameters.emplace_back(
                previous->bindingName.empty()
                    ? previous->name
                    : previous->bindingName,
                resolvedType(*previous, previous->type.get())
            );
        }
        helper.requiredParameterCount = helper.parameters.size();
    }
}


void IRBuilder::buildSwitch(
    const zplus::ast::SwitchStatement& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !currentBlock ||
        !statement.expression
    ) {
        return;
    }

    Value value =
        buildExpression(
            *statement.expression,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "switch expression lost its basic block"
        );
    }


    BasicBlock& endBlock =
        createBlock(
            function,
            "switch.end"
        );


    std::vector<BasicBlock*> caseBlocks;

    for (std::size_t i = 0;
         i < statement.cases.size();
         ++i) {

        caseBlocks.push_back(
            &createBlock(
                function,
                "switch.case"
            )
        );
    }


    BasicBlock* defaultBlock =
        nullptr;

    if (statement.hasDefault) {

        defaultBlock =
            &createBlock(
                function,
                "switch.default"
            );
    }


    Instruction instruction{
        Opcode::Switch
    };

    instruction.operands.push_back(
        value
    );


    for (std::size_t i = 0;
         i < statement.cases.size();
         ++i) {

        if (!statement.cases[i]) {
            continue;
        }

        if (!statement.cases[i]->value) {
            continue;
        }

        Value caseValue =
            buildExpression(
                *statement.cases[i]->value,
                module,
                function,
                currentBlock
            );

        if (!currentBlock) {
            throw std::runtime_error(
                "switch case expression lost its basic block"
            );
        }

        instruction.operands.push_back(
            caseValue
        );

        instruction.operands.push_back(
            Value{
                caseBlocks[i]->label
            }
        );
    }


    instruction.operands.push_back(
        Value{
            defaultBlock
                ? defaultBlock->label
                : endBlock.label
        }
    );


    currentBlock->emit(
        std::move(instruction)
    );


    breakTargets_.push_back(
        endBlock.label
    );
    breakScopeDepths_.push_back(deferScopeDepth_);


    for (std::size_t i = 0;
         i < statement.cases.size();
         ++i) {

        if (!statement.cases[i]) {
            continue;
        }

        BasicBlock* caseCurrent = caseBlocks[i];
        buildScopedStatements(
            statement.cases[i]->body, module, function, caseCurrent);

        if (
            caseCurrent &&
            !blockTerminated(caseCurrent)
        ) {

            caseCurrent->emit(
                Instruction{
                    Opcode::Branch,
                    {},
                    {
                        Value{endBlock.label}
                    }
                }
            );
        }
    }


    if (defaultBlock) {

        BasicBlock* defaultCurrent = defaultBlock;
        buildScopedStatements(
            statement.defaultBody, module, function, defaultCurrent);

        if (
            defaultCurrent &&
            !blockTerminated(defaultCurrent)
        ) {

            defaultCurrent->emit(
                Instruction{
                    Opcode::Branch,
                    {},
                    {
                        Value{endBlock.label}
                    }
                }
            );
        }
    }


    breakTargets_.pop_back();
    breakScopeDepths_.pop_back();

    currentBlock =
        &endBlock;
}


void IRBuilder::buildStruct(
    const zplus::ast::StructDeclaration& statement,
    Module& module
) const {

    if (statement.name.empty()) {
        throw std::runtime_error(
            "struct declaration has an empty name"
        );
    }

    const std::string canonicalName = statement.moduleName.empty()
        ? statement.name
        : statement.moduleName + "::" + statement.name;
    if (module.findStructType(canonicalName)) return;

    StructType type;
    type.name = canonicalName;
    type.packed = statement.packed;
    type.nativeLayout = statement.nativeLayout;
    type.explicitAlignment = statement.explicitAlignment;
    type.isExtern = statement.isExtern;
    type.externalName = statement.externalName;
    const zplus::semantic::Type declarationType = resolvedType(statement);
    for (const auto& argument : declarationType.arguments) {
        if (argument.kind == zplus::semantic::TypeKind::TypeParameter) {
            type.genericParameters.push_back({
                argument.name, argument.displayName, argument.constraints});
        }
    }
    for (const auto& field : statement.fields) {
        if (!field) continue;
        StructField irField;
        irField.name = field->name;
        irField.type = resolvedType(*field, field->type.get());
        irField.explicitAlignment = field->explicitAlignment;
        if (field->defaultValue) {
            const auto* literal =
                as<zplus::ast::Literal>(field->defaultValue.get());
            if (!literal) {
                throw std::runtime_error(
                    "struct field defaults must be literals in the current IR"
                );
            }
            irField.defaultValue = buildLiteral(*literal);
            irField.hasDefault = true;
        }
        type.fields.push_back(std::move(irField));
    }
    module.structTypes.push_back(std::move(type));
    module.types.push_back("struct:" + statement.name);
}


void IRBuilder::buildClass(
    const zplus::ast::ClassDeclaration& statement,
    Module& module
) const {

    if (statement.name.empty()) {
        throw std::runtime_error(
            "class declaration has an empty name"
        );
    }

    const std::string canonicalName = statement.moduleName.empty()
        ? statement.name
        : statement.moduleName + "::" + statement.name;
    const std::string typeName = "class:" + canonicalName;
    if (std::find(module.types.begin(), module.types.end(), typeName) ==
        module.types.end()) {
        module.types.push_back(typeName);
    }

    if (!module.findStructType(canonicalName)) {
        StructType type;
        type.name = canonicalName;
        const zplus::semantic::Type declarationType = resolvedType(statement);
        for (const auto& argument : declarationType.arguments) {
            if (argument.kind == zplus::semantic::TypeKind::TypeParameter) {
                type.genericParameters.push_back({
                    argument.name, argument.displayName, argument.constraints});
            }
        }
        for (const auto& field : statement.fields) {
            if (!field) continue;
            StructField irField;
            irField.name = field->name;
            irField.type = resolvedType(*field, field->type.get());
            if (field->initializer) {
                const auto* literal =
                    as<zplus::ast::Literal>(field->initializer.get());
                if (!literal) {
                    throw std::runtime_error(
                        "class field initializers must be literals");
                }
                irField.defaultValue = buildLiteral(*literal);
                irField.hasDefault = true;
            }
            type.fields.push_back(std::move(irField));
        }
        module.structTypes.push_back(std::move(type));
    }

    if (!statement.moduleName.empty()) {
        module.structAliases[statement.moduleName + "." + statement.name] =
            canonicalName;
    }

    for (const auto& method :
         statement.methods) {

        if (!method) {
            continue;
        }

        buildFunction(
            *method,
            module
        );
    }
}


void IRBuilder::buildEnum(
    const zplus::ast::EnumDeclaration& statement,
    Module& module
) const {

    if (statement.name.empty()) {
        throw std::runtime_error(
            "enum declaration has an empty name"
        );
    }

    const std::string canonicalName = statement.moduleName.empty()
        ? statement.name
        : statement.moduleName + "::" + statement.name;
    const std::string typeName = "enum:" + canonicalName;
    if (std::find(module.types.begin(), module.types.end(), typeName) !=
        module.types.end()) {
        return;
    }

    module.types.push_back(typeName);
    for (const auto& member : statement.values) {
        if (!member) continue;
        if (!member->resolvedValue) {
            throw std::runtime_error(
                "enum member has no semantically resolved integer value");
        }

        const double numericValue =
            static_cast<double>(*member->resolvedValue);
        Value value{std::to_string(*member->resolvedValue), Value::Kind::Number};
        value.type = zplus::semantic::Type::custom(canonicalName);
        value.numericValue = numericValue;
        value.hasNumericValue = true;
        const std::string memberName = statement.name + "." + member->name;
        module.enumConstants[memberName] = value;
        if (!statement.moduleName.empty()) {
            module.enumConstants[statement.moduleName + "." + memberName] = value;
            module.enumConstants[canonicalName + "." + member->name] = value;
        }
    }
}


void IRBuilder::buildNamespace(
    const zplus::ast::NamespaceDeclaration& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (statement.name.empty()) {
        throw std::runtime_error(
            "namespace declaration has an empty name"
        );
    }

    module.types.push_back(
        "namespace:" +
        statement.name
    );

    for (const auto& child :
         statement.body) {

        if (!child || !currentBlock) {
            continue;
        }

        const zplus::ast::Statement* declaration = child.get();
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }
        if (const auto* functionDeclaration =
                declaration
                    ? as<zplus::ast::FunctionDeclaration>(declaration)
                    : nullptr;
            functionDeclaration &&
            !functionDeclaration->namespaceName.empty()) {
            module.functionAliases[
                functionDeclaration->namespaceName + "." +
                functionDeclaration->name
            ] = functionDeclaration->internalName;
        }

        buildStatement(
            *child,
            module,
            function,
            currentBlock
        );

        if (
            !currentBlock ||
            blockTerminated(currentBlock)
        ) {
            break;
        }
    }
}


void IRBuilder::buildImport(
    const zplus::ast::ImportDeclaration& statement,
    Module& module
) const {

    if (statement.module.empty()) {
        throw std::runtime_error(
            "import has an empty module name"
        );
    }

    Instruction instruction{Opcode::Import};

    instruction.operands.push_back(
        Value{
            statement.module
        }
    );

    if (!statement.alias.empty()) {

        instruction.operands.push_back(
            Value{
                statement.alias
            }
        );
    }

    module.globals.push_back(
        std::move(instruction)
    );
}


void IRBuilder::buildExport(
    const zplus::ast::ExportDeclaration& statement,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!statement.declaration) {
        return;
    }

    buildStatement(
        *statement.declaration,
        module,
        function,
        currentBlock
    );
}


Value IRBuilder::buildExpression(
    const zplus::ast::Expression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!currentBlock) {
        throw std::runtime_error(
            "cannot emit expression without a basic block"
        );
    }

    const std::size_t initialBlockCount = function.blocks.size();
    BasicBlock* const initialBlock = currentBlock;
    const std::size_t initialInstructionCount =
        initialBlock->instructions.size();
    const auto forEachNewInstruction = [&](auto&& callback) {
        for (std::size_t index = initialInstructionCount;
             index < initialBlock->instructions.size(); ++index) {
            callback(initialBlock->instructions[index]);
        }
        for (std::size_t blockIndex = initialBlockCount;
             blockIndex < function.blocks.size(); ++blockIndex) {
            for (Instruction& instruction :
                 function.blocks[blockIndex].instructions) {
                callback(instruction);
            }
        }
    };

    Value result;
    if (const auto* literal = as<zplus::ast::Literal>(&expression)) {
        result = buildLiteral(*literal);
    } else if (const auto* identifier = as<zplus::ast::Identifier>(&expression)) {
        result = buildIdentifier(*identifier, module, function, currentBlock);
        result.name = module.resolveVariable(
            module.resolveFunction(result.name)
        );
    } else if (const auto* unary = as<zplus::ast::UnaryExpression>(&expression)) {
        result = buildUnary(*unary, module, function, currentBlock);
    } else if (const auto* binary = as<zplus::ast::BinaryExpression>(&expression)) {
        result = buildBinary(*binary, module, function, currentBlock);
    } else if (const auto* assignment = as<zplus::ast::AssignmentExpression>(&expression)) {
        result = buildAssignment(*assignment, module, function, currentBlock);
    } else if (const auto* conditional = as<zplus::ast::ConditionalExpression>(&expression)) {
        result = buildConditional(*conditional, module, function, currentBlock);
    } else if (const auto* lambda = as<zplus::ast::LambdaExpression>(&expression)) {
        result = buildLambda(*lambda, module, function, currentBlock);
    } else if (const auto* call = as<zplus::ast::CallExpression>(&expression)) {
        result = buildCall(*call, module, function, currentBlock);
    } else if (const auto* index = as<zplus::ast::IndexExpression>(&expression)) {
        result = buildIndex(*index, module, function, currentBlock);
    } else if (const auto* member = as<zplus::ast::MemberExpression>(&expression)) {
        result = buildMember(*member, module, function, currentBlock);
    } else if (const auto* array = as<zplus::ast::ArrayExpression>(&expression)) {
        result = buildArray(*array, module, function, currentBlock);
    } else if (const auto* tuple = as<zplus::ast::TupleExpression>(&expression)) {
        result = buildTuple(*tuple, module, function, currentBlock);
    } else {
        throw std::runtime_error("unsupported Z+ AST expression");
    }

    if (!expression.location.sourceFile.empty()) {
        forEachNewInstruction([&](Instruction& instruction) {
            if (instruction.location.sourceFile.empty()) {
                instruction.location = expression.location;
            }
        });
    }
    if (expression.resolvedType) {
        // Native aggregate values reached through a pointer are represented in
        // IR by their address. Keep that representation while lowering chained
        // field and array access; replacing it with the source-level aggregate
        // type makes later pointer arithmetic and casts lose their pointee.
        const bool nativeAggregateAddress =
            result.type.kind == zplus::semantic::TypeKind::Pointer &&
            result.type.elementType &&
            ((expression.resolvedType->kind ==
                  zplus::semantic::TypeKind::Custom &&
              module.findStructType(expression.resolvedType->name) &&
              module.findStructType(expression.resolvedType->name)->nativeLayout) ||
             expression.resolvedType->kind ==
                 zplus::semantic::TypeKind::Array);
        if (!nativeAggregateAddress) {
            result.type = *expression.resolvedType;
        }
        forEachNewInstruction([&](Instruction& instruction) {
            if (!nativeAggregateAddress && !result.name.empty() &&
                instruction.result == result.name) {
                instruction.resultType = result.type;
                instruction.resultTypeIsResolved = true;
            }
            if (instruction.opcode() == Opcode::Alloc &&
                !instruction.operands.empty() &&
                instruction.operands[0].name == result.name) {
                instruction.operands[0].type = result.type;
            }
        });
    }
    return result;
}


Value IRBuilder::buildLiteral(
    const zplus::ast::Literal& expression
) const {

    Value::Kind kind = Value::Kind::Unknown;
    switch (expression.kind) {
        case zplus::ast::Literal::Kind::Number:
            kind = Value::Kind::Number;
            break;
        case zplus::ast::Literal::Kind::String:
            kind = Value::Kind::String;
            break;
        case zplus::ast::Literal::Kind::Character:
            kind = Value::Kind::Character;
            break;
        case zplus::ast::Literal::Kind::Boolean:
            kind = Value::Kind::Boolean;
            break;
        case zplus::ast::Literal::Kind::Null:
            kind = Value::Kind::Null;
            break;
    }

    Value value{expression.value, kind};
    if (expression.resolvedType) value.type = *expression.resolvedType;
    if (kind == Value::Kind::Number) {
        double parsed = 0.0;
        if (zplus::numeric::parseLiteral(expression.value, parsed)) {
            value.numericValue = parsed;
            value.hasNumericValue = true;
        }
    }
    return value;
}


Value IRBuilder::buildIdentifier(
    const zplus::ast::Identifier& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (expression.name.empty()) {
        throw std::runtime_error(
            "identifier has an empty name"
        );
    }

    const std::string binding =
        expression.bindingName.empty()
            ? expression.name
            : expression.bindingName;
    if (expression.resolvedType &&
        expression.resolvedType->kind ==
            zplus::semantic::TypeKind::Function &&
        module.findFunction(expression.name)) {
        if (!currentBlock) {
            throw std::runtime_error("function reference lost its basic block");
        }
        const std::string result = nextTemporary();
        Instruction instruction{Opcode::FunctionRef, result};
        instruction.resultType = *expression.resolvedType;
        instruction.operands.push_back(
            Value{module.resolveFunction(expression.name),
                  Value::Kind::Identifier});
        currentBlock->emit(std::move(instruction));
        return Value{result, Value::Kind::Identifier};
    }
    const std::string variableName = module.resolveVariable(binding);
    if (expression.resolvedType && currentBlock &&
        expression.resolvedType->kind == zplus::semantic::TypeKind::Custom) {
        const StructType* structure =
            module.findStructType(expression.resolvedType->name);
        if (structure && structure->nativeLayout) {
            Value address{nextTemporary()};
            address.type = zplus::semantic::Type::pointer(
                *expression.resolvedType);
            Instruction instruction{
                Opcode::AddressOf, address.name,
                {Value{variableName, Value::Kind::Identifier}}};
            instruction.resultType = address.type;
            instruction.resultTypeIsResolved = true;
            instruction.location = expression.location;
            currentBlock->emit(std::move(instruction));
            return address;
        }
    }
    return Value{variableName, Value::Kind::Identifier};
}


Value IRBuilder::buildUnary(
    const zplus::ast::UnaryExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!expression.operand) {
        throw std::runtime_error(
            "unary expression has no operand"
        );
    }

    const bool increment =
        expression.operatorType == zplus::TokenType::PlusPlus;
    const bool decrement =
        expression.operatorType == zplus::TokenType::MinusMinus;
    const bool isMutation = increment || decrement;
    const auto* identifierTarget =
        as<zplus::ast::Identifier>(expression.operand.get());

    if (isMutation && !identifierTarget) {
        const zplus::semantic::Type targetType =
            expression.operand->resolvedType.value_or(
                resolvedType(expression));
        Value one{"1", Value::Kind::Number};
        one.numericValue = 1.0;
        one.hasNumericValue = true;
        one.type = targetType;

        const auto updateValue = [&](const Value& oldValue) {
            const std::string updatedName = nextTemporary();
            Instruction update{
                increment ? Opcode::Add : Opcode::Sub,
                updatedName,
                {oldValue, one}
            };
            update.resultType = targetType;
            update.resultTypeIsResolved = true;
            update.location = expression.location;
            currentBlock->emit(std::move(update));
            Value updated{updatedName};
            updated.type = targetType;
            return updated;
        };

        const auto loadThroughPointer = [&](const Value& pointer) {
            const std::string loadedName = nextTemporary();
            Instruction load{Opcode::Load, loadedName, {pointer}};
            load.resultType = targetType;
            load.resultTypeIsResolved = true;
            load.location = expression.location;
            currentBlock->emit(std::move(load));
            Value oldValue{loadedName};
            oldValue.type = targetType;
            return oldValue;
        };

        const auto storeThroughPointer = [&](const Value& pointer,
                                             const Value& value) {
            currentBlock->emit(Instruction{
                Opcode::StoreIndirect, {}, {pointer, value}});
        };

        const auto finishMutation = [&](const Value& oldValue,
                                        const Value& updatedValue) {
            return expression.prefix ? updatedValue : oldValue;
        };

        if (const auto* memberTarget =
                as<zplus::ast::MemberExpression>(expression.operand.get())) {
            if (!memberTarget->object) {
                throw std::runtime_error(
                    "increment/decrement member target has no object");
            }

            if (const auto* qualifier =
                    as<zplus::ast::Identifier>(memberTarget->object.get())) {
                const std::string qualifiedName =
                    qualifier->name + "." + memberTarget->member;
                const std::string variableName =
                    module.resolveVariable(qualifiedName);
                if (variableName != qualifiedName) {
                    Value variable{variableName, Value::Kind::Identifier};
                    variable.type = targetType;
                    const std::string resultName = nextTemporary();
                    const Opcode opcode = increment
                        ? (expression.prefix ? Opcode::PreInc : Opcode::PostInc)
                        : (expression.prefix ? Opcode::PreDec : Opcode::PostDec);
                    Instruction update{opcode, resultName, {variable}};
                    update.resultType = targetType;
                    update.resultTypeIsResolved = true;
                    update.location = expression.location;
                    currentBlock->emit(std::move(update));
                    Value result{resultName};
                    result.type = targetType;
                    return result;
                }
            }

            Value object = buildExpression(
                *memberTarget->object, module, function, currentBlock);
            if (!currentBlock) {
                throw std::runtime_error(
                    "increment/decrement member target lost its block");
            }

            const bool nativeAggregatePointer =
                object.type.kind == zplus::semantic::TypeKind::Pointer &&
                object.type.elementType &&
                object.type.elementType->kind ==
                    zplus::semantic::TypeKind::Custom &&
                module.findStructType(object.type.elementType->name) &&
                module.findStructType(object.type.elementType->name)->nativeLayout;
            if (nativeAggregatePointer) {
                const auto* structure = module.findStructType(
                    object.type.elementType->name);
                const auto field = std::find_if(
                    structure->fields.begin(), structure->fields.end(),
                    [&](const StructField& candidate) {
                        return candidate.name == memberTarget->member;
                    });
                if (field == structure->fields.end()) {
                    throw std::runtime_error("native struct '" + structure->name +
                        "' has no field '" + memberTarget->member + "'");
                }

                Value bytePointer{nextTemporary()};
                bytePointer.type = zplus::semantic::Type::pointer(
                    zplus::semantic::Type::u8());
                Instruction byteCast{Opcode::PointerCast, bytePointer.name, {object}};
                byteCast.resultType = bytePointer.type;
                byteCast.resultTypeIsResolved = true;
                currentBlock->emit(std::move(byteCast));

                const std::size_t offset = MemoryLayoutCalculator(module).offsetOf(
                    *object.type.elementType, memberTarget->member);
                if (offset != 0) {
                    Value offsetValue{std::to_string(offset), Value::Kind::Number};
                    offsetValue.numericValue = static_cast<double>(offset);
                    offsetValue.hasNumericValue = true;
                    offsetValue.type = zplus::semantic::Type::usize();
                    const std::string advancedName = nextTemporary();
                    Instruction advance{Opcode::Add, advancedName,
                                        {bytePointer, offsetValue}};
                    advance.resultType = bytePointer.type;
                    advance.resultTypeIsResolved = true;
                    currentBlock->emit(std::move(advance));
                    bytePointer = Value{advancedName};
                    bytePointer.type = zplus::semantic::Type::pointer(
                        zplus::semantic::Type::u8());
                }

                Value fieldPointer{nextTemporary()};
                fieldPointer.type = zplus::semantic::Type::pointer(field->type);
                Instruction fieldCast{Opcode::PointerCast, fieldPointer.name,
                                      {bytePointer}};
                fieldCast.resultType = fieldPointer.type;
                fieldCast.resultTypeIsResolved = true;
                currentBlock->emit(std::move(fieldCast));
                const Value oldValue = loadThroughPointer(fieldPointer);
                const Value updatedValue = updateValue(oldValue);
                storeThroughPointer(fieldPointer, updatedValue);
                return finishMutation(oldValue, updatedValue);
            }

            if (memberTarget->pointerAccess) {
                if (object.type.kind != zplus::semantic::TypeKind::Pointer ||
                    !object.type.elementType) {
                    throw std::runtime_error(
                        "pointer member increment requires a typed pointer");
                }
                const zplus::semantic::Type pointeeType =
                    *object.type.elementType;
                const std::string pointeeName = nextTemporary();
                Instruction dereference{Opcode::Load, pointeeName, {object}};
                dereference.resultType = pointeeType;
                dereference.resultTypeIsResolved = true;
                currentBlock->emit(std::move(dereference));
                object = Value{pointeeName};
                object.type = pointeeType;
            }

            const std::string oldName = nextTemporary();
            Instruction load{Opcode::Member, oldName,
                             {object, Value{memberTarget->member}}};
            load.resultType = targetType;
            load.resultTypeIsResolved = true;
            load.location = expression.location;
            currentBlock->emit(std::move(load));
            Value oldValue{oldName};
            oldValue.type = targetType;
            const Value updatedValue = updateValue(oldValue);
            currentBlock->emit(Instruction{
                Opcode::MemberStore, {},
                {object, Value{memberTarget->member}, updatedValue}});
            return finishMutation(oldValue, updatedValue);
        }

        if (const auto* indexTarget =
                as<zplus::ast::IndexExpression>(expression.operand.get())) {
            if (!indexTarget->object || !indexTarget->index) {
                throw std::runtime_error(
                    "increment/decrement index target is incomplete");
            }
            Value object = buildExpression(
                *indexTarget->object, module, function, currentBlock);
            Value index = buildExpression(
                *indexTarget->index, module, function, currentBlock);
            if (!currentBlock) {
                throw std::runtime_error(
                    "increment/decrement index target lost its block");
            }

            if (object.type.kind == zplus::semantic::TypeKind::Pointer &&
                object.type.elementType) {
                if (index.kind == Value::Kind::Number &&
                    !zplus::semantic::isIntegerType(index.type.kind) &&
                    index.hasNumericValue && std::isfinite(index.numericValue) &&
                    std::floor(index.numericValue) == index.numericValue) {
                    index.type = zplus::semantic::Type::isize();
                }
                const std::string addressName = nextTemporary();
                Instruction address{Opcode::Add, addressName, {object, index}};
                address.resultType = object.type;
                address.resultTypeIsResolved = true;
                currentBlock->emit(std::move(address));
                Value pointer{addressName};
                pointer.type = object.type;
                const Value oldValue = loadThroughPointer(pointer);
                const Value updatedValue = updateValue(oldValue);
                storeThroughPointer(pointer, updatedValue);
                return finishMutation(oldValue, updatedValue);
            }

            const std::string oldName = nextTemporary();
            Instruction load{Opcode::Index, oldName, {object, index}};
            load.resultType = targetType;
            load.resultTypeIsResolved = true;
            load.location = expression.location;
            currentBlock->emit(std::move(load));
            Value oldValue{oldName};
            oldValue.type = targetType;
            const Value updatedValue = updateValue(oldValue);
            currentBlock->emit(Instruction{
                Opcode::IndexStore, {}, {object, index, updatedValue}});
            return finishMutation(oldValue, updatedValue);
        }

        if (const auto* dereferenceTarget =
                as<zplus::ast::UnaryExpression>(expression.operand.get());
            dereferenceTarget &&
            dereferenceTarget->operatorType == zplus::TokenType::Star &&
            dereferenceTarget->operand) {
            const Value pointer = buildExpression(
                *dereferenceTarget->operand, module, function, currentBlock);
            const Value oldValue = loadThroughPointer(pointer);
            const Value updatedValue = updateValue(oldValue);
            storeThroughPointer(pointer, updatedValue);
            return finishMutation(oldValue, updatedValue);
        }
    }

    if (expression.operatorType == zplus::TokenType::Minus &&
        expression.resolvedType &&
        zplus::semantic::isSignedIntegerType(
            expression.resolvedType->kind)) {
        if (const auto* literal =
                as<zplus::ast::Literal>(expression.operand.get());
            literal &&
            literal->kind == zplus::ast::Literal::Kind::Number &&
            literal->value == std::to_string(
                std::uint64_t{1} <<
                (zplus::semantic::integerWidthBits(
                    expression.resolvedType->kind) - 1))) {
            auto minimum = *literal;
            minimum.value = "-" + literal->value;
            minimum.resolvedType = expression.resolvedType;
            return buildLiteral(minimum);
        }
    }

    if (expression.operatorType == zplus::TokenType::BitAnd) {
        if (const auto* dereference =
                as<zplus::ast::UnaryExpression>(expression.operand.get());
            dereference &&
            dereference->operatorType == zplus::TokenType::Star &&
            dereference->operand) {
            return buildExpression(
                *dereference->operand, module, function, currentBlock);
        }
        if (const auto* identifier =
                as<zplus::ast::Identifier>(expression.operand.get());
            identifier && expression.operand->resolvedType &&
            expression.operand->resolvedType->kind ==
                zplus::semantic::TypeKind::Custom) {
            const StructType* structure = module.findStructType(
                expression.operand->resolvedType->name);
            if (structure && structure->nativeLayout) {
                return buildExpression(
                    *expression.operand, module, function, currentBlock);
            }
        }
        if (const auto* indexTarget =
                as<zplus::ast::IndexExpression>(expression.operand.get());
            indexTarget && indexTarget->object && indexTarget->index) {
            const zplus::semantic::Type objectType =
                indexTarget->object->resolvedType.value_or(
                    resolvedType(*indexTarget->object));
            if (objectType.kind == zplus::semantic::TypeKind::Pointer &&
                objectType.elementType) {
                Value object = buildExpression(
                    *indexTarget->object, module, function, currentBlock);
                Value index = buildExpression(
                    *indexTarget->index, module, function, currentBlock);
                if (!currentBlock) {
                    throw std::runtime_error(
                        "indexed address-of lost its basic block");
                }
                if (index.kind == Value::Kind::Number &&
                    !zplus::semantic::isIntegerType(index.type.kind) &&
                    index.hasNumericValue && std::isfinite(index.numericValue) &&
                    std::floor(index.numericValue) == index.numericValue) {
                    index.type = zplus::semantic::Type::isize();
                }
                const std::string addressName = nextTemporary();
                Instruction address{Opcode::Add, addressName, {object, index}};
                address.resultType = object.type;
                address.resultTypeIsResolved = true;
                address.location = expression.location;
                currentBlock->emit(std::move(address));
                Value result{addressName};
                result.type = object.type;
                return result;
            }
        }

        if (const auto* memberTarget =
                as<zplus::ast::MemberExpression>(expression.operand.get());
            memberTarget && memberTarget->object) {
            const zplus::semantic::Type objectType =
                memberTarget->object->resolvedType.value_or(
                    resolvedType(*memberTarget->object));
            const zplus::semantic::Type* objectStructType = nullptr;
            if (objectType.kind == zplus::semantic::TypeKind::Custom) {
                objectStructType = &objectType;
            } else if (objectType.kind ==
                           zplus::semantic::TypeKind::Pointer &&
                       objectType.elementType &&
                       objectType.elementType->kind ==
                           zplus::semantic::TypeKind::Custom) {
                objectStructType = objectType.elementType.get();
            }
            if (objectStructType) {
                const auto* declaredStructure =
                    module.findStructType(objectStructType->name);
                if (declaredStructure && declaredStructure->nativeLayout) {
                    Value object = buildExpression(
                        *memberTarget->object, module, function, currentBlock);
                    if (!currentBlock) {
                        throw std::runtime_error(
                            "member address-of lost its basic block");
                    }
                    if (object.type.kind !=
                            zplus::semantic::TypeKind::Pointer ||
                        !object.type.elementType ||
                        object.type.elementType->kind !=
                            zplus::semantic::TypeKind::Custom) {
                        throw std::runtime_error(
                            "native aggregate member address requires aggregate storage");
                    }
                    const zplus::semantic::Type& structureType =
                        *object.type.elementType;
                    const auto* structure =
                        module.findStructType(structureType.name);
                    if (!structure || !structure->nativeLayout) {
                        throw std::runtime_error(
                            "native aggregate member address has an invalid layout");
                    }
                    const auto field = std::find_if(
                        structure->fields.begin(), structure->fields.end(),
                        [&](const StructField& candidate) {
                            return candidate.name == memberTarget->member;
                        });
                    if (field == structure->fields.end()) {
                        throw std::runtime_error(
                            "native struct '" + structure->name +
                            "' has no field '" + memberTarget->member + "'");
                    }
                    const std::size_t offset = MemoryLayoutCalculator(module)
                        .offsetOf(structureType, memberTarget->member);
                    Value bytePointer{nextTemporary()};
                    bytePointer.type = zplus::semantic::Type::pointer(
                        zplus::semantic::Type::u8());
                    Instruction byteCast{
                        Opcode::PointerCast, bytePointer.name, {object}};
                    byteCast.resultType = bytePointer.type;
                    byteCast.resultTypeIsResolved = true;
                    byteCast.location = expression.location;
                    currentBlock->emit(std::move(byteCast));
                    if (offset != 0) {
                        Value offsetValue{
                            std::to_string(offset), Value::Kind::Number};
                        offsetValue.numericValue = static_cast<double>(offset);
                        offsetValue.hasNumericValue = true;
                        offsetValue.type = zplus::semantic::Type::usize();
                        const std::string advancedName = nextTemporary();
                        Instruction advance{
                            Opcode::Add, advancedName,
                            {bytePointer, offsetValue}};
                        advance.resultType = bytePointer.type;
                        advance.resultTypeIsResolved = true;
                        advance.location = expression.location;
                        currentBlock->emit(std::move(advance));
                        bytePointer = Value{advancedName};
                        bytePointer.type = zplus::semantic::Type::pointer(
                            zplus::semantic::Type::u8());
                    }
                    Value result{nextTemporary()};
                    result.type = zplus::semantic::Type::pointer(field->type);
                    Instruction fieldCast{
                        Opcode::PointerCast, result.name, {bytePointer}};
                    fieldCast.resultType = result.type;
                    fieldCast.resultTypeIsResolved = true;
                    fieldCast.location = expression.location;
                    currentBlock->emit(std::move(fieldCast));
                    return result;
                }
            }
        }
    }

    if (expression.operatorType == zplus::TokenType::Star &&
        expression.resolvedType) {
        const bool nativeAggregate =
            expression.resolvedType->kind ==
                zplus::semantic::TypeKind::Custom &&
            module.findStructType(expression.resolvedType->name) &&
            module.findStructType(expression.resolvedType->name)->nativeLayout;
        if (nativeAggregate) {
            Value address = buildExpression(
                *expression.operand, module, function, currentBlock);
            address.type = zplus::semantic::Type::pointer(
                *expression.resolvedType);
            return address;
        }
    }

    Value operand =
        buildExpression(
            *expression.operand,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "unary expression lost its basic block"
        );
    }

    const std::string result =
        nextTemporary();

    Opcode opcode;

    switch (expression.operatorType) {

        case zplus::TokenType::Plus:
            opcode = Opcode::Pos;
            break;

        case zplus::TokenType::Minus:
            opcode = Opcode::Neg;
            break;

        case zplus::TokenType::Exclamation:
        case zplus::TokenType::Not:
            opcode = Opcode::Not;
            break;

        case zplus::TokenType::BitNot:
            opcode = Opcode::BitNot;
            break;

        case zplus::TokenType::Star:
            opcode = Opcode::Load;
            break;

        case zplus::TokenType::BitAnd:
            opcode = Opcode::AddressOf;
            break;

        case zplus::TokenType::PlusPlus:
            opcode =
                expression.prefix
                    ? Opcode::PreInc
                    : Opcode::PostInc;
            break;

        case zplus::TokenType::MinusMinus:
            opcode =
                expression.prefix
                    ? Opcode::PreDec
                    : Opcode::PostDec;
            break;

        default:
            throw std::runtime_error(
                "unsupported unary operator"
            );
    }

    currentBlock->emit(
        Instruction{
            opcode,
            result,
            {
                operand
            }
        }
    );

    return Value{result};
}


Value IRBuilder::buildLambda(
    const zplus::ast::LambdaExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    const std::string lambdaName =
        "__zp_lambda_" + std::to_string(lambdaCounter_++);

    std::vector<zplus::semantic::Type> captureTypes =
        expression.captureTypes;
    std::vector<zplus::semantic::Type> parameterTypes;
    for (const auto& parameter : expression.parameters) {
        parameterTypes.push_back(parameter
            ? parameter->resolvedType.value_or(
                  parameter->type
                      ? resolvedType(*parameter->type)
                      : zplus::semantic::Type::unknown())
            : zplus::semantic::Type::unknown());
    }
    zplus::semantic::Type returnType = expression.returnType
        ? resolvedType(*expression.returnType)
        : zplus::semantic::Type::voidType();

    Function& lambdaFunction = module.createFunction(lambdaName);
    lambdaFunction.location = expression.location;
    lambdaFunction.returnType = returnType;
    lambdaFunction.requiredParameterCount =
        expression.parameters.size();

    for (std::size_t index = 0; index < expression.captures.size(); ++index) {
        Parameter capture;
        capture.name = index < expression.captureBindings.size()
            ? expression.captureBindings[index]
            : expression.captures[index];
        capture.type = index < captureTypes.size()
            ? captureTypes[index]
            : zplus::semantic::Type::unknown();
        lambdaFunction.parameters.push_back(std::move(capture));
    }
    for (const auto& parameter : expression.parameters) {
        if (!parameter) continue;
        Parameter lambdaParameter;
        lambdaParameter.name = parameter->bindingName.empty()
            ? parameter->name
            : parameter->bindingName;
        lambdaParameter.type = parameter->resolvedType.value_or(
            parameter->type ? resolvedType(*parameter->type)
                            : zplus::semantic::Type::unknown());
        lambdaFunction.parameters.push_back(std::move(lambdaParameter));
    }

    BasicBlock& lambdaEntry = lambdaFunction.createBlock("entry");
    BasicBlock* lambdaBlock = &lambdaEntry;
    for (const Parameter& lambdaParameter : lambdaFunction.parameters) {
        lambdaBlock->emit(Instruction{
            Opcode::Param,
            {},
            {Value{lambdaParameter.name, Value::Kind::Identifier}}
        });
    }

    const std::size_t savedDeferDepth = deferScopeDepth_;
    std::vector<std::string> savedDeferScopeIds =
        std::move(deferScopeIds_);
    deferScopeDepth_ = 0;
    deferScopeIds_.clear();
    for (const auto& lambdaStatement : expression.body) {
        if (!lambdaStatement || !lambdaBlock) continue;
        buildStatement(*lambdaStatement, module, lambdaFunction, lambdaBlock);
        if (blockTerminated(lambdaBlock)) break;
    }
    deferScopeDepth_ = savedDeferDepth;
    deferScopeIds_ = std::move(savedDeferScopeIds);
    if (lambdaBlock && !blockTerminated(lambdaBlock)) {
        lambdaBlock->emit(Instruction{returnType.kind == zplus::semantic::TypeKind::Void
            ? Opcode::Ret
            : Opcode::Ret});
    }
    const std::string result = nextTemporary();
    Instruction closure{Opcode::ClosureCreate, result};
    const std::size_t scopeDepthBase =
        function.name == kTopLevelEntryName
            ? 2
            : function.name.starts_with("__zp_lambda_") ? 0 : 1;
    closure.scopeDepth = deferScopeDepth_ > scopeDepthBase
        ? deferScopeDepth_ - scopeDepthBase
        : 0;
    closure.resultType = zplus::semantic::Type::function(
        std::move(parameterTypes), returnType);
    closure.resultType.isClosureFunction = true;
    closure.operands.push_back(
        Value{lambdaName, Value::Kind::Identifier});
    for (const std::string& capture : expression.captures) {
        closure.operands.push_back(
            Value{capture, Value::Kind::Identifier});
    }
    if (!currentBlock) {
        throw std::runtime_error("lambda expression lost its basic block");
    }
    currentBlock->emit(std::move(closure));
    return Value{result};
}


Value IRBuilder::buildBinary(
    const zplus::ast::BinaryExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !expression.left ||
        !expression.right
    ) {
        throw std::runtime_error(
            "binary expression has a missing operand"
        );
    }

    Value left =
        buildExpression(
            *expression.left,
            module,
            function,
            currentBlock
        );

    const bool isAnd =
        expression.operatorType == zplus::TokenType::And ||
        expression.operatorType == zplus::TokenType::AndAnd;
    const bool isOr =
        expression.operatorType == zplus::TokenType::Or ||
        expression.operatorType == zplus::TokenType::OrOr;

    if (isAnd || isOr) {
        if (!currentBlock) {
            throw std::runtime_error(
                "logical expression lost its left operand block"
            );
        }

        const std::string result = nextTemporary();
        currentBlock->emit(Instruction{Opcode::Alloc, {}, {Value{result}}});

        BasicBlock& rightBlock = createBlock(function, "logic.right");
        BasicBlock& shortBlock = createBlock(function, "logic.short");
        BasicBlock& endBlock = createBlock(function, "logic.end");

        currentBlock->emit(Instruction{
            Opcode::ConditionalBranch,
            {},
            {
                left,
                Value{isAnd ? rightBlock.label : shortBlock.label},
                Value{isAnd ? shortBlock.label : rightBlock.label}
            }
        });

        shortBlock.emit(Instruction{
            Opcode::Store,
            {},
            {
                Value{result, Value::Kind::Identifier},
                Value{isOr ? "true" : "false", Value::Kind::Boolean}
            }
        });
        shortBlock.emit(Instruction{Opcode::Branch, {}, {Value{endBlock.label}}});

        BasicBlock* rightCurrent = &rightBlock;
        const Value right = buildExpression(
            *expression.right,
            module,
            function,
            rightCurrent
        );
        if (!rightCurrent || blockTerminated(rightCurrent)) {
            throw std::runtime_error(
                "logical expression right operand did not complete"
            );
        }
        rightCurrent->emit(Instruction{
            Opcode::Store,
            {},
            {
                Value{result, Value::Kind::Identifier},
                right
            }
        });
        rightCurrent->emit(Instruction{Opcode::Branch, {}, {Value{endBlock.label}}});

        currentBlock = &endBlock;
        return Value{result};
    }

    Value right;
    if (expression.operatorType == zplus::TokenType::Is) {
        const auto* typeName =
            as<zplus::ast::Identifier>(expression.right.get());
        if (!typeName) {
            throw std::runtime_error(
                "the right operand of 'is' must be a type identifier");
        }
        right = Value{typeName->name, Value::Kind::String};
    } else {
        right = buildExpression(
            *expression.right,
            module,
            function,
            currentBlock
        );
    }

    const bool leftInteger =
        zplus::semantic::isIntegerType(left.type.kind);
    const bool rightInteger =
        zplus::semantic::isIntegerType(right.type.kind);
    const auto isWholeIntegerLiteral = [](const Value& value) {
        if (value.kind != Value::Kind::Number || value.name.empty()) {
            return false;
        }
        if (value.name.find('.') != std::string::npos) return false;
        const bool hexadecimal =
            value.name.size() > 2 && value.name[0] == '0' &&
            (value.name[1] == 'x' || value.name[1] == 'X');
        const bool binary =
            value.name.size() > 2 && value.name[0] == '0' &&
            (value.name[1] == 'b' || value.name[1] == 'B');
        if (!hexadecimal && !binary &&
            value.name.find_first_of("eE") != std::string::npos) {
            return false;
        }
        return true;
    };
    if (leftInteger || rightInteger) {
        if (leftInteger && right.kind == Value::Kind::Number &&
            !zplus::semantic::isIntegerType(right.type.kind) &&
            isWholeIntegerLiteral(right)) {
            right.type = left.type;
        } else if (rightInteger &&
                   left.kind == Value::Kind::Number &&
                   !zplus::semantic::isIntegerType(left.type.kind) &&
                   isWholeIntegerLiteral(left)) {
            left.type = right.type;
        } else if (leftInteger && rightInteger) {
            const zplus::semantic::Type common =
                zplus::semantic::commonIntegerType(left.type, right.type);
            left.type = common;
            right.type = common;
        }
    }

    if (!currentBlock) {
        throw std::runtime_error(
            "binary expression lost its basic block"
        );
    }

    const std::string result =
        nextTemporary();

    Instruction instruction{
        binaryOpcode(expression.operatorType),
        result,
        {left, right}
    };
    instruction.location = expression.location;
    currentBlock->emit(std::move(instruction));

    return Value{result};
}


bool IRBuilder::hasInlineAggregateLayout(
    const Module& module,
    const zplus::semantic::Type& type
) const {
    if (type.kind == zplus::semantic::TypeKind::Array &&
        type.fixedArrayLength) {
        return true;
    }
    if (type.kind != zplus::semantic::TypeKind::Custom) return false;
    const StructType* structure = module.findStructType(type.name);
    return structure && structure->nativeLayout;
}

Value IRBuilder::buildAggregateSourceAddress(
    const zplus::ast::Expression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    const auto* dereference = as<zplus::ast::UnaryExpression>(&expression);
    Value source;
    if (dereference && dereference->operatorType == zplus::TokenType::Star &&
        dereference->operand) {
        source = buildExpression(
            *dereference->operand, module, function, currentBlock);
    } else {
        source = buildExpression(expression, module, function, currentBlock);
    }
    if (!currentBlock) {
        throw std::runtime_error("aggregate source lost its basic block");
    }
    if (source.type.kind != zplus::semantic::TypeKind::Pointer ||
        !source.type.elementType) {
        throw std::runtime_error(
            "native aggregate copies require pointer-backed aggregate storage");
    }
    return source;
}

void IRBuilder::emitAggregateCopy(
    const Module& module,
    const zplus::semantic::Type& type,
    const Value& destination,
    const Value& source,
    const zplus::ast::Location& location,
    BasicBlock*& currentBlock
) const {
    if (!currentBlock) {
        throw std::runtime_error("aggregate copy lost its basic block");
    }
    const std::size_t size = MemoryLayoutCalculator(module).sizeOf(type);
    const zplus::semantic::Type addressType = zplus::semantic::Type::usize();
    Value destinationAddress{nextTemporary()};
    destinationAddress.type = addressType;
    Instruction destinationCast{
        Opcode::PointerCast, destinationAddress.name, {destination}};
    destinationCast.resultType = addressType;
    destinationCast.resultTypeIsResolved = true;
    destinationCast.location = location;
    currentBlock->emit(std::move(destinationCast));

    Value sourceAddress{nextTemporary()};
    sourceAddress.type = addressType;
    Instruction sourceCast{Opcode::PointerCast, sourceAddress.name, {source}};
    sourceCast.resultType = addressType;
    sourceCast.resultTypeIsResolved = true;
    sourceCast.location = location;
    currentBlock->emit(std::move(sourceCast));

    Value sizeValue{std::to_string(size), Value::Kind::Number};
    sizeValue.type = addressType;
    sizeValue.numericValue = static_cast<double>(size);
    sizeValue.hasNumericValue = true;
    Instruction copy{
        Opcode::Call,
        {},
        {Value{"__zp_memmove", Value::Kind::Identifier},
         destinationAddress, sourceAddress, sizeValue}};
    copy.location = location;
    currentBlock->emit(std::move(copy));
}

Value IRBuilder::buildNativeStructValue(
    const StructType& structure,
    const zplus::semantic::Type& type,
    const std::vector<Value>& fields,
    Module& module,
    BasicBlock*& currentBlock,
    const zplus::ast::Location& location
) const {
    if (!structure.nativeLayout || fields.size() != structure.fields.size()) {
        throw std::runtime_error(
            "native struct initialization has an invalid field list");
    }
    if (!currentBlock) {
        throw std::runtime_error(
            "native struct initialization lost its basic block");
    }

    Value storage{nextTemporary(), Value::Kind::Identifier};
    storage.type = type;
    currentBlock->emit(Instruction{Opcode::Alloc, {}, {storage}});

    Value base{nextTemporary()};
    base.type = zplus::semantic::Type::pointer(type);
    Instruction address{Opcode::AddressOf, base.name, {storage}};
    address.resultType = base.type;
    address.resultTypeIsResolved = true;
    address.location = location;
    currentBlock->emit(std::move(address));

    zplus::semantic::TypeSubstitution substitutions;
    for (std::size_t index = 0;
         index < structure.genericParameters.size() &&
         index < type.arguments.size(); ++index) {
        substitutions.emplace(structure.genericParameters[index].id,
                              type.arguments[index]);
    }
    const MemoryLayoutCalculator layout(module);
    for (std::size_t index = 0; index < structure.fields.size(); ++index) {
        const StructField& field = structure.fields[index];
        const zplus::semantic::Type fieldType = substitutions.empty()
            ? field.type
            : zplus::semantic::substitute(field.type, substitutions);
        const std::size_t offset = layout.offsetOf(type, field.name);
        Value bytePointer{nextTemporary()};
        bytePointer.type = zplus::semantic::Type::pointer(
            zplus::semantic::Type::u8());
        Instruction byteCast{Opcode::PointerCast, bytePointer.name, {base}};
        byteCast.resultType = bytePointer.type;
        byteCast.resultTypeIsResolved = true;
        byteCast.location = location;
        currentBlock->emit(std::move(byteCast));
        if (offset != 0) {
            Value offsetValue{std::to_string(offset), Value::Kind::Number};
            offsetValue.numericValue = static_cast<double>(offset);
            offsetValue.hasNumericValue = true;
            offsetValue.type = zplus::semantic::Type::usize();
            Value advanced{nextTemporary()};
            advanced.type = bytePointer.type;
            Instruction advance{Opcode::Add, advanced.name,
                                {bytePointer, offsetValue}};
            advance.resultType = bytePointer.type;
            advance.resultTypeIsResolved = true;
            advance.location = location;
            currentBlock->emit(std::move(advance));
            bytePointer = advanced;
        }
        Value fieldPointer{nextTemporary()};
        fieldPointer.type = zplus::semantic::Type::pointer(fieldType);
        Instruction fieldCast{Opcode::PointerCast, fieldPointer.name,
                              {bytePointer}};
        fieldCast.resultType = fieldPointer.type;
        fieldCast.resultTypeIsResolved = true;
        fieldCast.location = location;
        currentBlock->emit(std::move(fieldCast));
        if (hasInlineAggregateLayout(module, fieldType)) {
            if (fieldType.kind == zplus::semantic::TypeKind::Array &&
                fieldType.fixedArrayLength &&
                fields[index].type.kind ==
                    zplus::semantic::TypeKind::Array) {
                std::function<void(const zplus::semantic::Type&,
                                   const Value&, const Value&)> initialize;
                initialize =
                    [&](const zplus::semantic::Type& currentType,
                        const Value& currentPointer,
                        const Value& currentSource) {
                    if (currentType.kind ==
                            zplus::semantic::TypeKind::Array &&
                        currentType.fixedArrayLength &&
                        currentType.elementType) {
                        const std::size_t elementSize =
                            MemoryLayoutCalculator(module).sizeOf(
                                *currentType.elementType);
                        for (std::size_t elementIndex = 0;
                             elementIndex < *currentType.fixedArrayLength;
                             ++elementIndex) {
                            const std::string elementName = nextTemporary();
                            Instruction element{
                                Opcode::Index, elementName,
                                {currentSource,
                                 Value{std::to_string(elementIndex),
                                       Value::Kind::Number}}};
                            element.resultType = *currentType.elementType;
                            element.resultTypeIsResolved = true;
                            element.location = location;
                            currentBlock->emit(std::move(element));
                            Value sourceElement{elementName};
                            sourceElement.type = *currentType.elementType;

                            Value bytePointer{nextTemporary()};
                            bytePointer.type =
                                zplus::semantic::Type::pointer(
                                    zplus::semantic::Type::u8());
                            Instruction byteCast{
                                Opcode::PointerCast, bytePointer.name,
                                {currentPointer}};
                            byteCast.resultType = bytePointer.type;
                            byteCast.resultTypeIsResolved = true;
                            byteCast.location = location;
                            currentBlock->emit(std::move(byteCast));
                            Value offsetPointer = bytePointer;
                            if (elementIndex != 0) {
                                Value offset{
                                    std::to_string(elementIndex * elementSize),
                                    Value::Kind::Number};
                                offset.numericValue =
                                    static_cast<double>(
                                        elementIndex * elementSize);
                                offset.hasNumericValue = true;
                                offset.type =
                                    zplus::semantic::Type::usize();
                                const std::string advancedName =
                                    nextTemporary();
                                Instruction advance{
                                    Opcode::Add, advancedName,
                                    {bytePointer, offset}};
                                advance.resultType = bytePointer.type;
                                advance.resultTypeIsResolved = true;
                                advance.location = location;
                                currentBlock->emit(std::move(advance));
                                offsetPointer = Value{advancedName};
                                offsetPointer.type = bytePointer.type;
                            }
                            Value elementPointer{nextTemporary()};
                            elementPointer.type =
                                zplus::semantic::Type::pointer(
                                    *currentType.elementType);
                            Instruction elementCast{
                                Opcode::PointerCast, elementPointer.name,
                                {offsetPointer}};
                            elementCast.resultType = elementPointer.type;
                            elementCast.resultTypeIsResolved = true;
                            elementCast.location = location;
                            currentBlock->emit(std::move(elementCast));
                            initialize(*currentType.elementType,
                                       elementPointer, sourceElement);
                        }
                        return;
                    }
                    Instruction store{
                        Opcode::StoreIndirect, {},
                        {currentPointer, currentSource}};
                    store.location = location;
                    currentBlock->emit(std::move(store));
                };
                initialize(fieldType, fieldPointer, fields[index]);
            } else {
                emitAggregateCopy(module, fieldType, fieldPointer,
                                  fields[index], location, currentBlock);
            }
        } else {
            Instruction store{Opcode::StoreIndirect, {},
                              {fieldPointer, fields[index]}};
            store.location = location;
            currentBlock->emit(std::move(store));
        }
    }
    return base;
}

Value IRBuilder::buildAssignment(
    const zplus::ast::AssignmentExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !expression.target ||
        !expression.value
    ) {
        throw std::runtime_error(
            "assignment has a missing target or value"
        );
    }

    if (const auto* indexTarget =
            as<zplus::ast::IndexExpression>(expression.target.get())) {
        if (!indexTarget->object || !indexTarget->index) {
            throw std::runtime_error("indexed assignment target is incomplete");
        }

        const Value object = buildExpression(
            *indexTarget->object,
            module,
            function,
            currentBlock
        );
        const Value index = buildExpression(
            *indexTarget->index,
            module,
            function,
            currentBlock
        );
        if (!currentBlock) {
            throw std::runtime_error("indexed assignment target lost its block");
        }

        if (object.type.kind == zplus::semantic::TypeKind::Pointer &&
            object.type.elementType) {
            Value pointerIndex = index;
            if (pointerIndex.kind == Value::Kind::Number &&
                !zplus::semantic::isIntegerType(pointerIndex.type.kind) &&
                pointerIndex.hasNumericValue &&
                std::isfinite(pointerIndex.numericValue) &&
                std::floor(pointerIndex.numericValue) ==
                    pointerIndex.numericValue) {
                pointerIndex.type = zplus::semantic::Type::isize();
            }
            const std::string addressName = nextTemporary();
            Instruction advance{
                Opcode::Add, addressName, {object, pointerIndex}};
            advance.resultType = object.type;
            advance.resultTypeIsResolved = true;
            currentBlock->emit(std::move(advance));
            Value address{addressName};
            address.type = object.type;
            if (hasInlineAggregateLayout(module, *object.type.elementType)) {
                if (expression.operatorType != zplus::TokenType::Equal) {
                    throw std::runtime_error(
                        "compound assignment is not defined for native aggregates");
                }
                Value source = buildAggregateSourceAddress(
                    *expression.value, module, function, currentBlock);
                emitAggregateCopy(
                    module, *object.type.elementType, address, source,
                    expression.location, currentBlock);
                return source;
            }
            Value assignedValue = buildExpression(
                *expression.value, module, function, currentBlock);
            if (!currentBlock) {
                throw std::runtime_error(
                    "pointer indexed assignment lost its block");
            }
            if (expression.operatorType != zplus::TokenType::Equal) {
                const std::string loadedName = nextTemporary();
                Instruction load{Opcode::Load, loadedName, {address}};
                load.resultType = *object.type.elementType;
                load.resultTypeIsResolved = true;
                currentBlock->emit(std::move(load));
                Opcode operationOpcode;
                switch (expression.operatorType) {
                    case zplus::TokenType::PlusEqual: operationOpcode = Opcode::Add; break;
                    case zplus::TokenType::MinusEqual: operationOpcode = Opcode::Sub; break;
                    case zplus::TokenType::StarEqual: operationOpcode = Opcode::Mul; break;
                    case zplus::TokenType::SlashEqual: operationOpcode = Opcode::Div; break;
                    case zplus::TokenType::PercentEqual: operationOpcode = Opcode::Mod; break;
                    case zplus::TokenType::AndEqual: operationOpcode = Opcode::BitAnd; break;
                    case zplus::TokenType::OrEqual: operationOpcode = Opcode::BitOr; break;
                    case zplus::TokenType::XorEqual: operationOpcode = Opcode::BitXor; break;
                    case zplus::TokenType::LeftShiftEqual: operationOpcode = Opcode::ShiftLeft; break;
                    case zplus::TokenType::RightShiftEqual: operationOpcode = Opcode::ShiftRight; break;
                    default:
                        throw std::runtime_error(
                            "unsupported pointer indexed assignment operator");
                }
                const std::string resultName = nextTemporary();
                Instruction operation{
                    operationOpcode, resultName,
                    {Value{loadedName}, assignedValue}};
                operation.resultType = resolvedType(expression);
                operation.resultTypeIsResolved = true;
                currentBlock->emit(std::move(operation));
                assignedValue = Value{resultName};
                assignedValue.type = *object.type.elementType;
            }
            currentBlock->emit(Instruction{
                Opcode::StoreIndirect, {}, {address, assignedValue}});
            return assignedValue;
        }

        Value assignedValue;
        if (expression.operatorType == zplus::TokenType::Equal) {
            assignedValue = buildExpression(
                *expression.value,
                module,
                function,
                currentBlock
            );
        } else {
            const std::string currentValueName = nextTemporary();
            Instruction load{Opcode::Index, currentValueName, {object, index}};
            load.resultType = indexTarget->resolvedType.value_or(
                zplus::semantic::Type::unknown());
            currentBlock->emit(std::move(load));

            const Value right = buildExpression(
                *expression.value,
                module,
                function,
                currentBlock
            );
            Opcode opcode;
            switch (expression.operatorType) {
                case zplus::TokenType::PlusEqual: opcode = Opcode::Add; break;
                case zplus::TokenType::MinusEqual: opcode = Opcode::Sub; break;
                case zplus::TokenType::StarEqual: opcode = Opcode::Mul; break;
                case zplus::TokenType::SlashEqual: opcode = Opcode::Div; break;
                case zplus::TokenType::PercentEqual: opcode = Opcode::Mod; break;
                case zplus::TokenType::AndEqual: opcode = Opcode::BitAnd; break;
                case zplus::TokenType::OrEqual: opcode = Opcode::BitOr; break;
                case zplus::TokenType::XorEqual: opcode = Opcode::BitXor; break;
                case zplus::TokenType::LeftShiftEqual: opcode = Opcode::ShiftLeft; break;
                case zplus::TokenType::RightShiftEqual: opcode = Opcode::ShiftRight; break;
                default:
                    throw std::runtime_error("unsupported indexed assignment operator");
            }
            const std::string resultName = nextTemporary();
            Instruction operation{
                opcode, resultName, {Value{currentValueName}, right}};
            operation.resultType = resolvedType(expression);
            currentBlock->emit(std::move(operation));
            assignedValue = Value{resultName};
        }
        if (!currentBlock) {
            throw std::runtime_error("indexed assignment value lost its block");
        }
        currentBlock->emit(Instruction{
            Opcode::IndexStore,
            {},
            {object, index, assignedValue}
        });
        return assignedValue;
    }

    if (const auto* dereferenceTarget =
            as<zplus::ast::UnaryExpression>(expression.target.get());
        dereferenceTarget &&
        dereferenceTarget->operatorType == zplus::TokenType::Star &&
        dereferenceTarget->operand) {
        const Value pointer = buildExpression(
            *dereferenceTarget->operand, module, function, currentBlock);
        if (!currentBlock) {
            throw std::runtime_error(
                "indirect assignment target lost its block");
        }
        if (pointer.type.kind == zplus::semantic::TypeKind::Pointer &&
            pointer.type.elementType &&
            hasInlineAggregateLayout(module, *pointer.type.elementType)) {
            if (expression.operatorType != zplus::TokenType::Equal) {
                throw std::runtime_error(
                    "compound assignment is not defined for native aggregates");
            }
            Value source = buildAggregateSourceAddress(
                *expression.value, module, function, currentBlock);
            emitAggregateCopy(
                module, *pointer.type.elementType, pointer, source,
                expression.location, currentBlock);
            return source;
        }
        Value assignedValue = buildExpression(
            *expression.value, module, function, currentBlock);
        if (!currentBlock) {
            throw std::runtime_error("indirect assignment lost its block");
        }
        if (expression.operatorType != zplus::TokenType::Equal) {
            const std::string loadedName = nextTemporary();
            Instruction load{Opcode::Load, loadedName, {pointer}};
            load.resultType = dereferenceTarget->resolvedType.value_or(
                zplus::semantic::Type::unknown());
            currentBlock->emit(std::move(load));
            Opcode operationOpcode;
            switch (expression.operatorType) {
                case zplus::TokenType::PlusEqual: operationOpcode = Opcode::Add; break;
                case zplus::TokenType::MinusEqual: operationOpcode = Opcode::Sub; break;
                case zplus::TokenType::StarEqual: operationOpcode = Opcode::Mul; break;
                case zplus::TokenType::SlashEqual: operationOpcode = Opcode::Div; break;
                case zplus::TokenType::PercentEqual: operationOpcode = Opcode::Mod; break;
                case zplus::TokenType::AndEqual: operationOpcode = Opcode::BitAnd; break;
                case zplus::TokenType::OrEqual: operationOpcode = Opcode::BitOr; break;
                case zplus::TokenType::XorEqual: operationOpcode = Opcode::BitXor; break;
                case zplus::TokenType::LeftShiftEqual: operationOpcode = Opcode::ShiftLeft; break;
                case zplus::TokenType::RightShiftEqual: operationOpcode = Opcode::ShiftRight; break;
                default:
                    throw std::runtime_error(
                        "unsupported indirect assignment operator");
            }
            const std::string resultName = nextTemporary();
            Instruction operation{
                operationOpcode, resultName, {Value{loadedName}, assignedValue}};
            operation.resultType = resolvedType(expression);
            currentBlock->emit(std::move(operation));
            assignedValue = Value{resultName};
        }
        Instruction store{
            Opcode::StoreIndirect, {}, {pointer, assignedValue}};
        currentBlock->emit(std::move(store));
        return assignedValue;
    }

    if (const auto* memberTarget =
            as<zplus::ast::MemberExpression>(expression.target.get());
        memberTarget && memberTarget->object) {
        if (const auto* qualifier =
                as<zplus::ast::Identifier>(memberTarget->object.get())) {
            const std::string qualifiedName =
                qualifier->name + "." + memberTarget->member;
            const std::string variableName =
                module.resolveVariable(qualifiedName);
            if (variableName != qualifiedName) {
                const Value value = buildExpression(
                    *expression.value, module, function, currentBlock);
                if (!currentBlock) {
                    throw std::runtime_error(
                        "module variable assignment lost its block");
                }
                currentBlock->emit(Instruction{
                    assignmentOpcode(expression.operatorType),
                    {},
                    {Value{variableName, Value::Kind::Identifier}, value}
                });
                return value;
            }
        }
    }

    if (const auto* memberTarget =
            as<zplus::ast::MemberExpression>(expression.target.get())) {
        if (!memberTarget->object) {
            throw std::runtime_error("member assignment has no object");
        }
        const Value object = buildExpression(
            *memberTarget->object, module, function, currentBlock);
        const bool nativeAggregatePointer =
            object.type.kind == zplus::semantic::TypeKind::Pointer &&
            object.type.elementType &&
            object.type.elementType->kind == zplus::semantic::TypeKind::Custom &&
            module.findStructType(object.type.elementType->name) &&
            module.findStructType(object.type.elementType->name)->nativeLayout;
        if ((memberTarget->pointerAccess || nativeAggregatePointer) &&
            nativeAggregatePointer) {
            const auto* structure = module.findStructType(
                object.type.elementType->name);
            const auto field = std::find_if(
                structure->fields.begin(), structure->fields.end(),
                [&](const StructField& candidate) {
                    return candidate.name == memberTarget->member;
                });
            if (field == structure->fields.end()) {
                throw std::runtime_error("native struct '" + structure->name +
                    "' has no field '" + memberTarget->member + "'");
            }
            if (field->type.kind == zplus::semantic::TypeKind::Custom &&
                !hasInlineAggregateLayout(module, field->type)) {
                throw std::runtime_error(
                    "assigning a native aggregate field by value is unsupported; "
                    "assign its scalar fields through the aggregate pointer");
            }
            const std::size_t offset = MemoryLayoutCalculator(module).offsetOf(
                *object.type.elementType, memberTarget->member);
            Value bytePointer{nextTemporary()};
            bytePointer.type = zplus::semantic::Type::pointer(
                zplus::semantic::Type::u8());
            Instruction byteCast{Opcode::PointerCast, bytePointer.name, {object}};
            byteCast.resultType = bytePointer.type;
            byteCast.resultTypeIsResolved = true;
            currentBlock->emit(std::move(byteCast));
            if (offset != 0) {
                Value offsetValue{std::to_string(offset), Value::Kind::Number};
                offsetValue.numericValue = static_cast<double>(offset);
                offsetValue.hasNumericValue = true;
                offsetValue.type = zplus::semantic::Type::usize();
                const std::string advancedName = nextTemporary();
                Instruction advance{Opcode::Add, advancedName,
                                    {bytePointer, offsetValue}};
                advance.resultType = bytePointer.type;
                advance.resultTypeIsResolved = true;
                currentBlock->emit(std::move(advance));
                bytePointer = Value{advancedName};
                bytePointer.type = zplus::semantic::Type::pointer(
                    zplus::semantic::Type::u8());
            }
            const zplus::semantic::Type fieldPointerType =
                zplus::semantic::Type::pointer(field->type);
            const std::string fieldPointerName = nextTemporary();
            Instruction fieldCast{Opcode::PointerCast, fieldPointerName,
                                  {bytePointer}};
            fieldCast.resultType = fieldPointerType;
            fieldCast.resultTypeIsResolved = true;
            currentBlock->emit(std::move(fieldCast));
            Value fieldPointer{fieldPointerName};
            fieldPointer.type = fieldPointerType;
            if (hasInlineAggregateLayout(module, field->type)) {
                if (expression.operatorType != zplus::TokenType::Equal) {
                    throw std::runtime_error(
                        "compound assignment is not defined for native aggregates");
                }
                Value source = buildAggregateSourceAddress(
                    *expression.value, module, function, currentBlock);
                emitAggregateCopy(
                    module, field->type, fieldPointer, source,
                    expression.location, currentBlock);
                return source;
            }
            Value assignedValue = buildExpression(
                *expression.value, module, function, currentBlock);
            if (!currentBlock) {
                throw std::runtime_error("native pointer field assignment lost its block");
            }
            if (expression.operatorType != zplus::TokenType::Equal) {
                const std::string currentValue = nextTemporary();
                Instruction load{Opcode::Load, currentValue, {fieldPointer}};
                load.resultType = field->type;
                load.resultTypeIsResolved = true;
                currentBlock->emit(std::move(load));
                Opcode opcode;
                switch (expression.operatorType) {
                    case zplus::TokenType::PlusEqual: opcode = Opcode::Add; break;
                    case zplus::TokenType::MinusEqual: opcode = Opcode::Sub; break;
                    case zplus::TokenType::StarEqual: opcode = Opcode::Mul; break;
                    case zplus::TokenType::SlashEqual: opcode = Opcode::Div; break;
                    case zplus::TokenType::PercentEqual: opcode = Opcode::Mod; break;
                    case zplus::TokenType::AndEqual: opcode = Opcode::BitAnd; break;
                    case zplus::TokenType::OrEqual: opcode = Opcode::BitOr; break;
                    case zplus::TokenType::XorEqual: opcode = Opcode::BitXor; break;
                    case zplus::TokenType::LeftShiftEqual: opcode = Opcode::ShiftLeft; break;
                    case zplus::TokenType::RightShiftEqual: opcode = Opcode::ShiftRight; break;
                    default:
                        throw std::runtime_error(
                            "unsupported native pointer field assignment operator");
                }
                const std::string resultName = nextTemporary();
                Instruction operation{opcode, resultName,
                                      {Value{currentValue}, assignedValue}};
                operation.resultType = resolvedType(expression);
                operation.resultTypeIsResolved = true;
                currentBlock->emit(std::move(operation));
                assignedValue = Value{resultName};
                assignedValue.type = field->type;
            }
            currentBlock->emit(Instruction{
                Opcode::StoreIndirect, {}, {fieldPointer, assignedValue}});
            return assignedValue;
        }
        Value memberObject = object;
        if (memberTarget->pointerAccess) {
            if (object.type.kind != zplus::semantic::TypeKind::Pointer ||
                !object.type.elementType) {
                throw std::runtime_error(
                    "pointer member assignment requires a typed pointer");
            }
            const std::string pointeeName = nextTemporary();
            Instruction dereference{Opcode::Load, pointeeName, {object}};
            dereference.resultType = *object.type.elementType;
            dereference.resultTypeIsResolved = true;
            currentBlock->emit(std::move(dereference));
            memberObject = Value{pointeeName};
            memberObject.type = *object.type.elementType;
        }
        Value assignedValue = buildExpression(
            *expression.value, module, function, currentBlock);
        if (!currentBlock) {
            throw std::runtime_error("member assignment lost its block");
        }
        if (expression.operatorType != zplus::TokenType::Equal) {
            const std::string currentValue = nextTemporary();
            Instruction load{
                Opcode::Member, currentValue,
                {memberObject, Value{memberTarget->member}}};
            load.resultType = memberTarget->resolvedType.value_or(
                zplus::semantic::Type::unknown());
            currentBlock->emit(std::move(load));
            Opcode opcode;
            switch (expression.operatorType) {
                case zplus::TokenType::PlusEqual: opcode = Opcode::Add; break;
                case zplus::TokenType::MinusEqual: opcode = Opcode::Sub; break;
                case zplus::TokenType::StarEqual: opcode = Opcode::Mul; break;
                case zplus::TokenType::SlashEqual: opcode = Opcode::Div; break;
                case zplus::TokenType::PercentEqual: opcode = Opcode::Mod; break;
                case zplus::TokenType::AndEqual: opcode = Opcode::BitAnd; break;
                case zplus::TokenType::OrEqual: opcode = Opcode::BitOr; break;
                case zplus::TokenType::XorEqual: opcode = Opcode::BitXor; break;
                case zplus::TokenType::LeftShiftEqual: opcode = Opcode::ShiftLeft; break;
                case zplus::TokenType::RightShiftEqual: opcode = Opcode::ShiftRight; break;
                default:
                    throw std::runtime_error(
                        "unsupported compound member assignment operator");
            }
            const std::string result = nextTemporary();
            Instruction operation{
                opcode, result, {Value{currentValue}, assignedValue}};
            operation.resultType = resolvedType(expression);
            currentBlock->emit(std::move(operation));
            assignedValue = Value{result};
        }
        currentBlock->emit(Instruction{
            Opcode::MemberStore, {},
            {memberObject, Value{memberTarget->member}, assignedValue}
        });
        return assignedValue;
    }
    Value value =
        buildExpression(
            *expression.value,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "assignment lost its basic block"
        );
    }


    if (const auto* identifier =
            as<zplus::ast::Identifier>(
                expression.target.get()
            )) {

        if (identifier->name.empty()) {
            throw std::runtime_error(
                "assignment target has an empty name"
            );
        }

        const std::string targetName = identifier->bindingName.empty()
            ? module.resolveVariable(
                  module.resolveFunction(identifier->name)
              )
            : identifier->bindingName;
        currentBlock->emit(
            Instruction{
                assignmentOpcode(
                    expression.operatorType
                ),
                {},
                {
                    Value{targetName, Value::Kind::Identifier},
                    value
                }
            }
        );

        return value;
    }


    if (
        as<zplus::ast::MemberExpression>(
            expression.target.get()
        ) ||
        as<zplus::ast::IndexExpression>(
            expression.target.get()
        )
    ) {

        Value target =
            buildExpression(
                *expression.target,
                module,
                function,
                currentBlock
            );

        if (!currentBlock) {
            throw std::runtime_error(
                "assignment target lost its basic block"
            );
        }

        currentBlock->emit(
            Instruction{
                assignmentOpcode(
                    expression.operatorType
                ),
                {},
                {
                    target,
                    value
                }
            }
        );

        return value;
    }


    throw std::runtime_error(
        "invalid assignment target"
    );
}


Value IRBuilder::buildConditional(
    const zplus::ast::ConditionalExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !expression.condition ||
        !expression.thenExpression ||
        !expression.elseExpression
    ) {
        throw std::runtime_error(
            "conditional expression is incomplete"
        );
    }

    Value condition =
        buildExpression(
            *expression.condition,
            module,
            function,
            currentBlock
        );

    Value thenValue =
        buildExpression(
            *expression.thenExpression,
            module,
            function,
            currentBlock
        );

    Value elseValue =
        buildExpression(
            *expression.elseExpression,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "conditional expression lost its basic block"
        );
    }

    const std::string result =
        nextTemporary();

    currentBlock->emit(
        Instruction{
            Opcode::Select,
            result,
            {
                condition,
                thenValue,
                elseValue
            }
        }
    );

    return Value{result};
}


Value IRBuilder::buildCall(
    const zplus::ast::CallExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!expression.callee) {
        throw std::runtime_error(
            "call expression has no callee"
        );
    }

    if (const auto* identifier =
            as<zplus::ast::Identifier>(expression.callee.get());
        identifier && identifier->name == "ptrCast") {
        if (expression.arguments.size() != 1 ||
            !expression.arguments.front()) {
            throw std::runtime_error(
                "ptrCast<T>(value) requires exactly one argument");
        }
        Value source = buildExpression(
            *expression.arguments.front(), module, function, currentBlock);
        const std::string result = nextTemporary();
        Instruction cast{Opcode::PointerCast, result, {source}};
        cast.resultType = resolvedType(expression);
        cast.resultTypeIsResolved = true;
        cast.location = expression.location;
        currentBlock->emit(std::move(cast));
        Value converted{result};
        converted.type = resolvedType(expression);
        return converted;
    }

    if (const auto* identifier =
            as<zplus::ast::Identifier>(expression.callee.get());
        identifier && (identifier->name == "sizeof" ||
                       identifier->name == "alignof" ||
                       identifier->name == "offsetof")) {
        if (expression.resolvedTypeArguments.size() != 1) {
            throw std::runtime_error("layout query is missing its resolved type");
        }
        const MemoryLayoutCalculator calculator(module);
        std::size_t result = 0;
        if (identifier->name == "sizeof") {
            result = calculator.sizeOf(expression.resolvedTypeArguments.front());
        } else if (identifier->name == "alignof") {
            result = calculator.alignOf(expression.resolvedTypeArguments.front());
        } else {
            if (expression.arguments.size() != 1 || !expression.arguments.front()) {
                throw std::runtime_error("offsetof<T> requires a field name");
            }
            const auto* field = as<zplus::ast::Literal>(
                expression.arguments.front().get());
            if (!field || field->kind != zplus::ast::Literal::Kind::String) {
                throw std::runtime_error("offsetof<T> field name must be a string literal");
            }
            result = calculator.offsetOf(expression.resolvedTypeArguments.front(),
                                         field->value);
        }
        Value constant{std::to_string(result), Value::Kind::Number};
        constant.numericValue = static_cast<double>(result);
        constant.hasNumericValue = true;
        constant.type = zplus::semantic::Type::usize();
        return constant;
    }

    if (const auto* identifier =
            as<zplus::ast::Identifier>(expression.callee.get());
        identifier &&
        (identifier->name == "number" || identifier->name == "int" ||
         identifier->name == "i8" || identifier->name == "i16" ||
         identifier->name == "i32" || identifier->name == "i64" ||
         identifier->name == "u8" || identifier->name == "u16" ||
         identifier->name == "u32" || identifier->name == "u64" ||
         identifier->name == "isize" || identifier->name == "usize")) {
        if (expression.arguments.size() != 1 || !expression.arguments.front()) {
            throw std::runtime_error(
                identifier->name + "(value) expects exactly one argument");
        }
        Value source = buildExpression(
            *expression.arguments.front(), module, function, currentBlock);
        const std::string result = nextTemporary();
        Instruction conversion{Opcode::ConvertInt, result, {source}};
        conversion.resultType = resolvedType(expression);
        conversion.resultTypeIsResolved = true;
        conversion.location = expression.location;
        currentBlock->emit(std::move(conversion));
        Value converted{result};
        converted.type = resolvedType(expression);
        return converted;
    }

    const auto* memberCallee =
        as<zplus::ast::MemberExpression>(expression.callee.get());
    const bool instanceMethod =
        memberCallee && memberCallee->requiresReceiver;
    Value callee;
    bool directCall = false;
    if (memberCallee && !memberCallee->resolvedName.empty()) {
        callee = Value{memberCallee->resolvedName, Value::Kind::Identifier};
        directCall = true;
    } else if (memberCallee && memberCallee->object) {
        if (const auto* qualifier =
                as<zplus::ast::Identifier>(memberCallee->object.get())) {
            const std::string qualifiedName =
                qualifier->name + "." + memberCallee->member;
            const std::string resolvedName =
                module.resolveFunction(qualifiedName);
            if (module.findFunction(resolvedName)) {
                callee = Value{resolvedName, Value::Kind::Identifier};
                directCall = true;
            } else {
                callee = buildExpression(
                    *expression.callee, module, function, currentBlock);
            }
        } else {
            callee = buildExpression(
                *expression.callee, module, function, currentBlock);
        }
    } else if (instanceMethod) {
        callee = buildExpression(
            *expression.callee, module, function, currentBlock);
        directCall = true;
    } else if (const auto* identifier =
                   as<zplus::ast::Identifier>(expression.callee.get())) {
        const std::string resolved =
            identifier->bindingName.empty()
                ? identifier->name
                : identifier->bindingName;
        const std::string functionName =
            module.resolveFunction(resolved);
        const std::string resolvedByName =
            module.resolveFunction(identifier->name);
        const std::string resolvedByBinding =
            identifier->bindingName.empty()
                ? resolvedByName
                : module.resolveFunction(identifier->bindingName);
        const std::string directName =
            module.findFunction(functionName)
                ? functionName
                : module.findFunction(resolvedByName)
                    ? resolvedByName
                    : module.findFunction(resolvedByBinding)
                        ? resolvedByBinding
                        : std::string();
        const bool directIdentifier =
            !directName.empty() &&
            (identifier->bindingName.empty() ||
             identifier->bindingName == identifier->name ||
             !directName.starts_with("__zplus_binding$"));
        if (directIdentifier) {
            callee = Value{directName, Value::Kind::Identifier};
            directCall = true;
        } else {
            callee = buildExpression(*expression.callee, module, function, currentBlock);
        }
        callee.type = resolvedType(*expression.callee);
        if (callee.type.kind ==
                zplus::semantic::TypeKind::Function &&
            callee.type.isClosureFunction) {
            directCall = true;
        }
    } else {
        callee = buildExpression(*expression.callee, module, function, currentBlock);
    }

    if (!currentBlock) {
        throw std::runtime_error(
            "call expression lost its basic block"
        );
    }

    const std::string result =
        nextTemporary();

    if (callee.kind == Value::Kind::Identifier) {
        const StructType* structure = module.findStructType(callee.name);
        if (structure) {
            const zplus::semantic::Type structValueType =
                resolvedType(expression);
            std::vector<Value> fieldValues;
            fieldValues.reserve(structure->fields.size());
            std::size_t argumentIndex = 0;
            for (const auto& field : structure->fields) {
                if (argumentIndex < expression.arguments.size() &&
                    expression.arguments[argumentIndex]) {
                    fieldValues.push_back(buildExpression(
                        *expression.arguments[argumentIndex],
                        module, function, currentBlock));
                    ++argumentIndex;
                } else if (field.hasDefault) {
                    fieldValues.push_back(field.defaultValue);
                } else {
                    throw std::runtime_error(
                        "missing required constructor argument for struct '" +
                        structure->name + "'");
                }
            }
            if (structure->nativeLayout) {
                return buildNativeStructValue(
                    *structure, structValueType, fieldValues, module,
                    currentBlock, expression.location);
            }
            Instruction instruction{Opcode::StructNew, result};
            instruction.genericTypeArguments = expression.resolvedTypeArguments;
            instruction.resultType = structValueType;
            Value structType{structure->name};
            structType.type = instruction.resultType;
            instruction.operands.push_back(std::move(structType));
            instruction.operands.insert(instruction.operands.end(),
                                        fieldValues.begin(),
                                        fieldValues.end());
            currentBlock->emit(std::move(instruction));
            return Value{result};
        }
    }

    const auto* calleeIdentifier =
        as<zplus::ast::Identifier>(expression.callee.get());
    const bool directBuiltin =
        (calleeIdentifier && calleeIdentifier->bindingName.empty()) ||
        callee.name == "string" || callee.name == "character" ||
        callee.name == "bool" ||
        callee.name.find("::") != std::string::npos ||
        callee.name == "say" || callee.name == "printz" ||
        callee.name == "pop" || callee.name == "push" ||
        callee.name == "insert" || callee.name == "remove" ||
        callee.name == "clear" || callee.name == "contains" ||
        callee.name == "length" || callee.name == "toString" ||
        callee.name == "to_string" || callee.name == "toNumber" ||
        callee.name == "to_number" || callee.name == "format" ||
        callee.name == "range" || callee.name == "min" ||
        callee.name == "max" || callee.name == "abs" ||
        callee.name == "sqrt" || callee.name == "floor" ||
        callee.name == "ceil" || callee.name == "round" ||
        callee.name == "read" || callee.name == "read_integer" ||
        callee.name == "read_number" || callee.name == "read_boolean" ||
        callee.name == "print" || callee.name == "println" ||
        callee.name == "normalize" || callee.name == "text::normalize" ||
        callee.name == "time" ||
        callee.name == "printm" || callee.name.starts_with("__zp_") ||
        callee.name.starts_with("__z");
    if (directBuiltin) directCall = true;
    const bool indirectCall = !directCall;
    Instruction instruction{
        indirectCall ? Opcode::CallIndirect : Opcode::Call,
        result
    };
    instruction.location = expression.location;
    instruction.genericTypeArguments = expression.resolvedTypeArguments;
    zplus::semantic::Type callType = resolvedType(expression);
    if (callType.kind == zplus::semantic::TypeKind::TypeParameter &&
        !expression.resolvedTypeArguments.empty()) {
        callType = expression.resolvedTypeArguments.front();
    }
    if (const Function* target = module.findFunction(callee.name)) {
        if (target->genericParameters.empty()) {
            callType = target->returnType;
        } else {
            zplus::semantic::TypeSubstitution substitutions;
            const std::size_t count =
                std::min(target->genericParameters.size(),
                         expression.resolvedTypeArguments.size());
            for (std::size_t index = 0; index < count; ++index) {
                substitutions.emplace(
                    target->genericParameters[index].id,
                    expression.resolvedTypeArguments[index]);
            }
            callType =
                zplus::semantic::substitute(target->returnType, substitutions);
        }
    }
    instruction.resultType = callType;

    instruction.operands.push_back(
        callee
    );

    std::vector<Value> arguments;
    if (instanceMethod) {
        arguments.push_back(buildExpression(
            *memberCallee->object, module, function, currentBlock));
        if (!currentBlock) {
            throw std::runtime_error(
                "method receiver lost its basic block");
        }
    }
    for (const auto& argument :
         expression.arguments) {

        if (!argument) {
            continue;
        }

        arguments.push_back(
            buildExpression(
                *argument,
                module,
                function,
                currentBlock
            )
        );

        if (!currentBlock) {
            throw std::runtime_error(
                "call argument lost its basic block"
            );
        }
    }

    if (const Function* target = module.findFunction(callee.name)) {
        for (std::size_t i = arguments.size(); i < target->parameters.size(); ++i) {
            const std::string& helperName =
                target->parameters[i].defaultFunction;
            if (helperName.empty()) {
                throw std::runtime_error(
                    "missing required argument while building call to '" +
                    callee.name + "'"
                );
            }

            const std::string defaultResult = nextTemporary();
            Instruction defaultCall{Opcode::Call, defaultResult};
            defaultCall.resultType = target->parameters[i].type;
            defaultCall.genericTypeArguments = expression.resolvedTypeArguments;
            defaultCall.operands.push_back(
                Value{helperName, Value::Kind::Identifier}
            );
            for (std::size_t preceding = 0; preceding < i; ++preceding) {
                defaultCall.operands.push_back(arguments[preceding]);
            }
            currentBlock->emit(std::move(defaultCall));
            Value defaultArgument{defaultResult};
            defaultArgument.type = target->parameters[i].type;
            arguments.push_back(std::move(defaultArgument));
        }
    }

    instruction.operands.insert(
        instruction.operands.end(),
        arguments.begin(),
        arguments.end()
    );

    currentBlock->emit(
        std::move(instruction)
    );

    Value callResult{result};
    if (callType.kind == zplus::semantic::TypeKind::Custom) {
        const StructType* structure =
            module.findStructType(callType.name);
        if (structure && structure->nativeLayout) {
            callResult.type =
                zplus::semantic::Type::pointer(callType);
            return callResult;
        }
    }
    callResult.type = callType;
    return callResult;
}


Value IRBuilder::buildIndex(
    const zplus::ast::IndexExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (
        !expression.object ||
        !expression.index
    ) {
        throw std::runtime_error(
            "index expression is incomplete"
        );
    }

    Value object =
        buildExpression(
            *expression.object,
            module,
            function,
            currentBlock
        );

    Value index =
        buildExpression(
            *expression.index,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "index expression lost its basic block"
        );
    }

    const std::string result =
        nextTemporary();

    if (object.type.kind == zplus::semantic::TypeKind::Pointer &&
        object.type.elementType) {
        Value pointerIndex = index;
        if (pointerIndex.kind == Value::Kind::Number &&
            !zplus::semantic::isIntegerType(pointerIndex.type.kind) &&
            pointerIndex.hasNumericValue &&
            std::isfinite(pointerIndex.numericValue) &&
            std::floor(pointerIndex.numericValue) == pointerIndex.numericValue) {
            pointerIndex.type = zplus::semantic::Type::isize();
        }
        const std::string addressName = nextTemporary();
        Instruction advance{
            Opcode::Add, addressName, {object, pointerIndex}};
        advance.resultType = object.type;
        advance.resultTypeIsResolved = true;
        currentBlock->emit(std::move(advance));
        Value address{addressName};
        address.type = object.type;
        if (object.type.elementType->kind ==
                zplus::semantic::TypeKind::Array &&
            object.type.elementType->fixedArrayLength &&
            object.type.elementType->elementType) {
            const std::string elementPointerName = nextTemporary();
            const zplus::semantic::Type elementPointerType =
                zplus::semantic::Type::pointer(
                    *object.type.elementType->elementType);
            Instruction cast{Opcode::PointerCast, elementPointerName, {address}};
            cast.resultType = elementPointerType;
            cast.resultTypeIsResolved = true;
            currentBlock->emit(std::move(cast));
            Value elementPointer{elementPointerName};
            elementPointer.type = elementPointerType;
            return elementPointer;
        }
        const auto* structure =
            object.type.elementType->kind == zplus::semantic::TypeKind::Custom
                ? module.findStructType(object.type.elementType->name)
                : nullptr;
        if (structure && structure->nativeLayout) {
            return address;
        }
        Instruction load{Opcode::Load, result, {address}};
        load.resultType = *object.type.elementType;
        load.resultTypeIsResolved = true;
        currentBlock->emit(std::move(load));
        Value value{result};
        value.type = *object.type.elementType;
        return value;
    }

    Instruction instruction{Opcode::Index, result, {object, index}};
    instruction.location = expression.location;
    currentBlock->emit(std::move(instruction));

    return Value{
        result
    };
}


Value IRBuilder::buildMember(
    const zplus::ast::MemberExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!expression.object) {
        throw std::runtime_error(
            "member expression has no object"
        );
    }

    if (expression.member.empty()) {
        throw std::runtime_error(
            "member expression has an empty member name"
        );
    }

    if (!expression.resolvedName.empty()) {
        return Value{expression.resolvedName, Value::Kind::Identifier};
    }

    if (const auto* enumType =
            as<zplus::ast::Identifier>(expression.object.get())) {
        const std::string qualifiedName =
            enumType->name + "." + expression.member;
        if (const Value* constant = module.findEnumConstant(qualifiedName)) {
            return *constant;
        }
    } else if (const auto* qualifiedEnum =
                   as<zplus::ast::MemberExpression>(expression.object.get())) {
        const auto* moduleName =
            as<zplus::ast::Identifier>(qualifiedEnum->object.get());
        if (moduleName) {
            const std::string qualifiedName =
                moduleName->name + "." + qualifiedEnum->member + "." +
                expression.member;
            if (const Value* constant = module.findEnumConstant(qualifiedName)) {
                return *constant;
            }
        }
    }

    if (const auto* qualifier =
            as<zplus::ast::Identifier>(expression.object.get())) {
        const std::string qualifiedName =
            qualifier->name + "." + expression.member;
        const std::string functionName = module.resolveFunction(qualifiedName);
        if (functionName != qualifiedName) {
            return Value{functionName, Value::Kind::Identifier};
        }
        const std::string variableName = module.resolveVariable(qualifiedName);
        if (variableName != qualifiedName) {
            return Value{variableName, Value::Kind::Identifier};
        }
    }

    Value object =
        buildExpression(
            *expression.object,
            module,
            function,
            currentBlock
        );

    if (!currentBlock) {
        throw std::runtime_error(
            "member expression lost its basic block"
        );
    }
    const bool objectIsNativeAggregatePointer =
        object.type.kind == zplus::semantic::TypeKind::Pointer &&
        object.type.elementType &&
        object.type.elementType->kind == zplus::semantic::TypeKind::Custom &&
        module.findStructType(object.type.elementType->name) &&
        module.findStructType(object.type.elementType->name)->nativeLayout;
    if ((expression.pointerAccess || objectIsNativeAggregatePointer) &&
        object.type.kind == zplus::semantic::TypeKind::Pointer &&
        object.type.elementType &&
        object.type.elementType->kind == zplus::semantic::TypeKind::Custom) {
        const auto* structure = module.findStructType(object.type.elementType->name);
        if (structure && structure->nativeLayout) {
            const auto field = std::find_if(
                structure->fields.begin(), structure->fields.end(),
                [&](const StructField& candidate) {
                    return candidate.name == expression.member;
                });
            if (field == structure->fields.end()) {
                throw std::runtime_error("native struct '" + structure->name +
                    "' has no field '" + expression.member + "'");
            }
            const MemoryLayoutCalculator layout(module);
            const std::size_t offset = layout.offsetOf(
                *object.type.elementType, expression.member);
            Value bytePointer{nextTemporary()};
            bytePointer.type = zplus::semantic::Type::pointer(
                zplus::semantic::Type::u8());
            Instruction byteCast{Opcode::PointerCast, bytePointer.name, {object}};
            byteCast.resultType = bytePointer.type;
            byteCast.resultTypeIsResolved = true;
            currentBlock->emit(std::move(byteCast));
            if (offset != 0) {
                Value offsetValue{std::to_string(offset), Value::Kind::Number};
                offsetValue.numericValue = static_cast<double>(offset);
                offsetValue.hasNumericValue = true;
                offsetValue.type = zplus::semantic::Type::usize();
                const std::string advancedName = nextTemporary();
                Instruction advance{Opcode::Add, advancedName,
                                    {bytePointer, offsetValue}};
                advance.resultType = bytePointer.type;
                advance.resultTypeIsResolved = true;
                currentBlock->emit(std::move(advance));
                bytePointer = Value{advancedName};
                bytePointer.type = zplus::semantic::Type::pointer(
                    zplus::semantic::Type::u8());
            }
            const zplus::semantic::Type fieldType = field->type;
            const zplus::semantic::Type storageType =
                fieldType.kind == zplus::semantic::TypeKind::Array &&
                fieldType.fixedArrayLength && fieldType.elementType
                    ? *fieldType.elementType : fieldType;
            const std::string fieldPointerName = nextTemporary();
            const zplus::semantic::Type fieldPointerType =
                zplus::semantic::Type::pointer(storageType);
            Instruction fieldCast{Opcode::PointerCast, fieldPointerName,
                                  {bytePointer}};
            fieldCast.resultType = fieldPointerType;
            fieldCast.resultTypeIsResolved = true;
            currentBlock->emit(std::move(fieldCast));
            Value fieldPointer{fieldPointerName};
            fieldPointer.type = fieldPointerType;
            if (fieldType.kind == zplus::semantic::TypeKind::Array &&
                fieldType.fixedArrayLength) {
                return fieldPointer;
            }
            if (fieldType.kind == zplus::semantic::TypeKind::Custom) {
                Value aggregate{fieldPointerName};
                aggregate.type = fieldPointerType;
                return aggregate;
            }
            const std::string loadedName = nextTemporary();
            Instruction load{Opcode::Load, loadedName, {fieldPointer}};
            load.resultType = fieldType;
            load.resultTypeIsResolved = true;
            currentBlock->emit(std::move(load));
            Value loaded{loadedName};
            loaded.type = fieldType;
            return loaded;
        }
    }
    if (expression.pointerAccess) {
        if (object.type.kind != zplus::semantic::TypeKind::Pointer ||
            !object.type.elementType) {
            throw std::runtime_error(
                "pointer member access requires a typed pointer");
        }
        const zplus::semantic::Type pointeeType = *object.type.elementType;
        const std::string pointeeName = nextTemporary();
        Instruction dereference{Opcode::Load, pointeeName, {object}};
        dereference.resultType = pointeeType;
        dereference.resultTypeIsResolved = true;
        currentBlock->emit(std::move(dereference));
        object = Value{pointeeName};
        object.type = pointeeType;
    }

    const std::string result =
        nextTemporary();

    currentBlock->emit(
        Instruction{
            Opcode::Member,
            result,
            {
                object,
                Value{expression.member}
            }
        }
    );

    return Value{
        result
    };
}


Value IRBuilder::buildArray(
    const zplus::ast::ArrayExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {

    if (!currentBlock) {
        throw std::runtime_error(
            "array expression has no basic block"
        );
    }

    const std::string result =
        nextTemporary();

    Instruction instruction{
        Opcode::Array,
        result
    };

    for (const auto& element :
         expression.elements) {

        if (!element) {
            continue;
        }

        instruction.operands.push_back(
            buildExpression(
                *element,
                module,
                function,
                currentBlock
            )
        );

        if (!currentBlock) {
            throw std::runtime_error(
                "array element lost its basic block"
            );
        }
    }

    currentBlock->emit(
        std::move(instruction)
    );

    return Value{
        result
    };
}

Value IRBuilder::buildTuple(
    const zplus::ast::TupleExpression& expression,
    Module& module,
    Function& function,
    BasicBlock*& currentBlock
) const {
    if (!currentBlock) {
        throw std::runtime_error("tuple expression has no basic block");
    }
    Instruction instruction{Opcode::Array, nextTemporary()};
    for (const auto& element : expression.elements) {
        if (!element) {
            throw std::runtime_error("tuple expression has a missing element");
        }
        instruction.operands.push_back(
            buildExpression(*element, module, function, currentBlock));
        if (!currentBlock) {
            throw std::runtime_error("tuple element lost its basic block");
        }
    }
    const std::string result = instruction.result;
    instruction.resultType = resolvedType(expression);
    instruction.resultTypeIsResolved = true;
    currentBlock->emit(std::move(instruction));
    Value value{result};
    value.type = resolvedType(expression);
    return value;
}

} // namespace zplus::ir
