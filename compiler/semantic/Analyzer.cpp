#include "Analyzer.hpp"

#include "../ir/MemoryLayout.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <functional>
#include <limits>
#include <sstream>
#include <string_view>
#include <utility>

namespace zplus::semantic {

namespace {


template <typename T, typename U>
const T* as(const U* node) {
    return dynamic_cast<const T*>(node);
}

bool hasTypeParameter(const Type& type) {
    if (type.kind == TypeKind::TypeParameter) return true;
    if (type.elementType && hasTypeParameter(*type.elementType)) return true;
    for (const Type& argument : type.arguments) {
        if (hasTypeParameter(argument)) return true;
    }
    for (const Type& parameter : type.parameters) {
        if (hasTypeParameter(parameter)) return true;
    }
    return type.returnType && hasTypeParameter(*type.returnType);
}

bool satisfiesConstraint(const Type& type, TypeConstraint constraint) {
    if (type.kind == TypeKind::TypeParameter) {
        return std::find(type.constraints.begin(), type.constraints.end(),
                         constraint) != type.constraints.end();
    }
    if (constraint == TypeConstraint::Numeric) {
        return type.kind == TypeKind::Number || isIntegerType(type.kind);
    }
    return type.kind == TypeKind::Number || isIntegerType(type.kind) ||
        type.kind == TypeKind::String ||
        type.kind == TypeKind::Character ||
        type.kind == TypeKind::Boolean ||
        type.kind == TypeKind::Null ||
        type.kind == TypeKind::Custom ||
        type.kind == TypeKind::Array ||
        type.kind == TypeKind::Tuple ||
        type.kind == TypeKind::Pointer;
}

constexpr std::int64_t kMaxExactEnumValue = 9007199254740991LL;

bool parseEnumInteger(
    const zplus::ast::Expression& expression,
    std::int64_t& value
) {
    const zplus::ast::Literal* literal = as<zplus::ast::Literal>(&expression);
    bool negative = false;
    if (const auto* unary = as<zplus::ast::UnaryExpression>(&expression)) {
        if (unary->operatorType != zplus::TokenType::Minus &&
            unary->operatorType != zplus::TokenType::Plus) {
            return false;
        }
        negative = unary->operatorType == zplus::TokenType::Minus;
        literal = as<zplus::ast::Literal>(unary->operand.get());
    }
    if (!literal || literal->kind != zplus::ast::Literal::Kind::Number) {
        return false;
    }

    const std::string_view spelling = literal->value;
    int base = 10;
    std::size_t prefixLength = 0;
    if (spelling.size() > 2 && spelling[0] == '0' &&
        (spelling[1] == 'x' || spelling[1] == 'X')) {
        base = 16;
        prefixLength = 2;
    } else if (spelling.size() > 2 && spelling[0] == '0' &&
               (spelling[1] == 'b' || spelling[1] == 'B')) {
        base = 2;
        prefixLength = 2;
    }
    if (prefixLength == spelling.size()) return false;

    std::uint64_t magnitude = 0;
    const char* begin = spelling.data() + prefixLength;
    const char* end = spelling.data() + spelling.size();
    const auto parsed = std::from_chars(begin, end, magnitude, base);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        magnitude > static_cast<std::uint64_t>(kMaxExactEnumValue)) {
        return false;
    }
    value = static_cast<std::int64_t>(magnitude);
    if (negative) value = -value;
    return true;
}

} // namespace


void Analyzer::enterScope(
    const std::vector<zplus::ast::Stmt>* statements,
    const zplus::ast::Location* anchor
) {
    const std::size_t parentId = scopeIds_.empty() ? 0 : scopeIds_.back();
    const std::size_t scopeId = nextScopeId_++;
    LanguageScope scope;
    scope.id = scopeId;
    scope.parentId = parentId;
    if (anchor) {
        scope.sourceFile = anchor->sourceFile;
        scope.startLine = anchor->line;
        scope.startColumn = 1;
        scope.endLine = std::max(anchor->line, anchor->endLine);
    }
    if (statements) {
        for (const auto& statement : *statements) {
            if (!statement) continue;
            const auto& location = statement->location;
            if (scope.sourceFile.empty()) scope.sourceFile = location.sourceFile;
            if (scope.startLine == 0 || location.line < scope.startLine) {
                scope.startLine = location.line;
            }
            scope.endLine = std::max(scope.endLine,
                std::max(location.endLine, location.line));
        }
    }
    if (scope.startLine > 0) {
        scope.startColumn = 1;
        scope.endColumn = std::numeric_limits<int>::max();
    }
    scopes_.emplace_back();
    scopeIds_.push_back(scopeId);
    languageScopes_.push_back(std::move(scope));
}

void Analyzer::exitScope() {

    if (!scopes_.empty()) {
        scopes_.pop_back();
        scopeIds_.pop_back();
    }
}

Symbol* Analyzer::findSymbol(
    const std::string& name
) {

    for (auto it = scopes_.rbegin();
         it != scopes_.rend();
         ++it) {

        auto found =
            it->find(name);

        if (found != it->end()) {
            return &found->second;
        }
    }

    return nullptr;
}

const Symbol* Analyzer::findSymbol(
    const std::string& name
) const {

    for (auto it = scopes_.rbegin();
         it != scopes_.rend();
         ++it) {

        auto found =
            it->find(name);

        if (found != it->end()) {
            return &found->second;
        }
    }

    return nullptr;
}

const Symbol* Analyzer::findModuleSymbol(
    const std::string& module,
    const std::string& name
) const {
    return findSymbol(module + "::" + name);
}

std::string Analyzer::moduleNameForFile(const std::string& sourceFile) const {
    if (sourceFile.empty()) return {};
    const auto knownModule = moduleNamesByFile_.find(sourceFile);
    if (knownModule != moduleNamesByFile_.end()) return knownModule->second;
    for (const auto& scope : scopes_) {
        for (const auto& [key, symbol] : scope) {
            if (symbol.sourceFile == sourceFile && !symbol.moduleName.empty()) {
                return symbol.moduleName;
            }
        }
    }
    return {};
}

std::string Analyzer::createBindingName() {
    return "__zplus_binding$" + std::to_string(nextBindingId_++);
}

bool Analyzer::declareSymbol(
    const Symbol& symbol
) {

    if (scopes_.empty()) {
        enterScope();
    }

    Symbol stored = symbol;
    stored.scopeId = scopeIds_.empty() ? 0 : scopeIds_.back();

    auto& scope =
        scopes_.back();

    if (
        scope.find(symbol.name) !=
        scope.end()
    ) {
        return false;
    }

    scope.emplace(
        stored.name,
        stored
    );

    if (!stored.sourceFile.empty() && stored.declarationLocation.line > 0) {
        std::string signature;
        if (stored.type.kind == TypeKind::Function) {
            signature = "(";
            for (std::size_t index = 0; index < stored.type.parameters.size(); ++index) {
                if (index) signature += ", ";
                signature += typeName(stored.type.parameters[index]);
            }
            signature += ") -> ";
            signature += stored.type.returnType
                ? typeName(*stored.type.returnType)
                : "void";
        }
        languageSymbols_.push_back({
            stored.bindingName.empty() ? stored.name : stored.bindingName,
            stored.originalName.empty() ? stored.name : stored.originalName,
            stored.kind,
            typeName(stored.type),
            signature,
            stored.ownerType,
            stored.moduleName,
            stored.sourceFile,
            stored.scopeId,
            stored.declarationLocation.line,
            stored.declarationLocation.column,
            stored.isPublic,
            stored.isConst,
            stored.isBuiltin
        });
    }

    return true;
}

Analyzer::DefiniteAssignmentState
Analyzer::snapshotDefiniteAssignment() const {
    return definiteAssignment_;
}

void Analyzer::restoreDefiniteAssignment(
    const DefiniteAssignmentState& state
) {
    definiteAssignment_ = state;
}

void Analyzer::mergeDefiniteAssignment(
    const DefiniteAssignmentState& left,
    const DefiniteAssignmentState& right
) {
    definiteAssignment_ = left;
    for (auto& [binding, initialized] : definiteAssignment_) {
        const auto found = right.find(binding);
        initialized = initialized && found != right.end() && found->second;
    }
    for (const auto& [binding, initialized] : right) {
        if (!definiteAssignment_.contains(binding)) {
            definiteAssignment_[binding] = false;
        }
    }
}

bool Analyzer::isDefinitelyAssigned(const Symbol& symbol) const {
    if (symbol.bindingName.empty()) return symbol.initialized;
    const auto found = definiteAssignment_.find(symbol.bindingName);
    return found != definiteAssignment_.end() ? found->second : symbol.initialized;
}

void Analyzer::markDefinitelyAssigned(const Symbol& symbol) {
    if (!symbol.bindingName.empty()) {
        definiteAssignment_[symbol.bindingName] = true;
    }
}

void Analyzer::markDefinitelyAssigned(
    const zplus::ast::Identifier& identifier
) {
    if (Symbol* symbol = findSymbol(identifier.name)) {
        if (!symbol->bindingName.empty()) {
            definiteAssignment_[symbol->bindingName] = true;
        }
    }
}


void Analyzer::error(
    const zplus::ast::Node& node,
    const std::string& message,
    zplus::DiagnosticCategory category
) {

    error(
        node.location,
        message,
        category
    );
}

void Analyzer::error(
    const zplus::ast::Location& location,
    const std::string& message,
    zplus::DiagnosticCategory category
) {

    errors_.push_back({
        message,
        location.sourceFile,
        static_cast<std::size_t>(location.line),
        static_cast<std::size_t>(location.column),
        "E2001",
        category
    });
}

void Analyzer::warning(
    const zplus::ast::Node& node,
    const std::string& message
) {
    warnings_.emplace_back(
        message,
        node.location.sourceFile,
        static_cast<std::size_t>(node.location.line),
        static_cast<std::size_t>(node.location.column)
    );
}


bool Analyzer::isUnknown(
    const Type& type
) const {

    return type.kind ==
        TypeKind::Unknown;
}

bool Analyzer::isNumeric(
    const Type& type
) const {

    return type.kind == TypeKind::Number ||
        isIntegerType(type.kind) ||
        (type.kind == TypeKind::TypeParameter &&
         std::find(type.constraints.begin(), type.constraints.end(),
                   TypeConstraint::Numeric) != type.constraints.end());
}

bool Analyzer::isBoolean(
    const Type& type
) const {

    return type.kind ==
        TypeKind::Boolean;
}

std::string Analyzer::typeName(
    const Type& type
) const {
    return zplus::semantic::typeName(type);
}

bool Analyzer::typesEqual(
    const Type& left,
    const Type& right
) const {
    return zplus::semantic::typesEqual(left, right);
}

bool Analyzer::isAssignable(
    const Type& target,
    const Type& value
) const {
    return zplus::semantic::isAssignable(target, value);
}


Type Analyzer::resolveType(
    const zplus::ast::Type& type
) {

    switch (type.kind) {

        case zplus::ast::Type::Kind::Number:
            return Type::number();

        case zplus::ast::Type::Kind::String:
            return Type::string();

        case zplus::ast::Type::Kind::Character:
            return Type::character();

        case zplus::ast::Type::Kind::Boolean:
            return Type::boolean();

        case zplus::ast::Type::Kind::Void:
            return Type::voidType();

        case zplus::ast::Type::Kind::Custom: {
            if (type.name == "int") return Type::intType();
            if (type.name == "i8") return Type::i8();
            if (type.name == "i16") return Type::i16();
            if (type.name == "i32") return Type::i32();
            if (type.name == "i64") return Type::i64();
            if (type.name == "u8") return Type::u8();
            if (type.name == "u16") return Type::u16();
            if (type.name == "u32") return Type::u32();
            if (type.name == "u64") return Type::u64();
            if (type.name == "isize") return Type::isize();
            if (type.name == "usize") return Type::usize();
            if (const Type* parameter = findGenericTypeParameter(type.name)) {
                if (!type.arguments.empty()) {
                    error(type, "type parameter '" + type.name +
                                    "' cannot have type arguments",
                          zplus::DiagnosticCategory::Type);
                }
                return *parameter;
            }
            const std::string sourceModule =
                moduleNameForFile(type.location.sourceFile).empty()
                    ? currentModuleName_
                    : moduleNameForFile(type.location.sourceFile);
            const std::string qualifiedName = sourceModule.empty()
                ? type.name
                : sourceModule + "::" + type.name;
            const auto localType = userTypes_.find(qualifiedName);
            auto resolvedDeclaration = localType;
            if (resolvedDeclaration == userTypes_.end()) {
                resolvedDeclaration = userTypes_.find(type.name);
            }
            if (resolvedDeclaration != userTypes_.end()) {
                const Type& declaration = resolvedDeclaration->second;
                if (type.arguments.size() != declaration.arguments.size()) {
                    const std::string expected =
                        declaration.arguments.empty()
                            ? "no type arguments"
                            : "exactly " +
                                  std::to_string(declaration.arguments.size()) +
                                  " type argument(s)";
                    error(type, "type '" + type.name + "' requires " + expected,
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                std::vector<Type> arguments;
                arguments.reserve(type.arguments.size());
                TypeSubstitution substitutions;
                for (std::size_t index = 0; index < type.arguments.size(); ++index) {
                    if (!type.arguments[index]) {
                        arguments.push_back(Type::unknown());
                        continue;
                    }
                    Type argument = resolveType(*type.arguments[index]);
                    if (!unify(declaration.arguments[index], argument, substitutions)) {
                        error(*type.arguments[index],
                              "type argument '" + typeName(argument) +
                                  "' does not satisfy the constraint for '" +
                                  typeName(declaration.arguments[index]) + "'",
                              zplus::DiagnosticCategory::Type);
                    }
                    arguments.push_back(std::move(argument));
                }
                return Type::custom(declaration.name, std::move(arguments));
            }
            if (ambiguousPublicTypeNames_.contains(type.name)) {
                error(type, "type '" + type.name +
                                "' is ambiguous across imported modules");
                return Type::unknown();
            }
            const auto privateType = privateTypeOwners_.find(type.name);
            if (privateType != privateTypeOwners_.end() &&
                privateType->second != sourceModule) {
                error(type, "type '" + type.name + "' is private to module '" +
                                privateType->second + "'");
                return Type::unknown();
            }
            if (!type.arguments.empty()) {
                error(type, "unknown generic type '" + type.name + "'",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            return Type::custom(type.name);
        }

        case zplus::ast::Type::Kind::Array:
            if (!type.elementType) {
                return Type(TypeKind::Array);
            }
            return type.fixedArrayLength
                ? Type::fixedArray(resolveType(*type.elementType),
                                   *type.fixedArrayLength)
                : Type::array(resolveType(*type.elementType));

        case zplus::ast::Type::Kind::Tuple: {
            std::vector<Type> elements;
            elements.reserve(type.arguments.size());
            for (const auto& argument : type.arguments) {
                elements.push_back(argument
                    ? resolveType(*argument)
                    : Type::unknown());
            }
            return Type::tuple(std::move(elements));
        }

        case zplus::ast::Type::Kind::Optional:
            if (!type.elementType) {
                return Type(TypeKind::Optional);
            }
            return Type::optional(resolveType(*type.elementType));

        case zplus::ast::Type::Kind::Pointer:
            if (!type.elementType) {
                error(type, "pointer type requires an element type",
                      zplus::DiagnosticCategory::Type);
                return Type(TypeKind::Pointer);
            }
            return Type::pointer(resolveType(*type.elementType));

        case zplus::ast::Type::Kind::Function: {
            std::vector<Type> parameters;
            parameters.reserve(type.parameters.size());
            for (const auto& parameter : type.parameters) {
                parameters.push_back(parameter
                    ? resolveType(*parameter)
                    : Type::unknown());
            }
            const Type returnType = type.returnType
                ? resolveType(*type.returnType)
                : Type::voidType();
            return Type::function(std::move(parameters), returnType);
        }

        default:
            return Type::unknown();
    }
}

void Analyzer::pushGenericTypeParameters(
    const std::vector<zplus::ast::GenericParameter>& parameters,
    const std::string& owner
) {
    std::unordered_map<std::string, Type> scope;
    std::vector<GenericTypeParameter> orderedParameters;
    orderedParameters.reserve(parameters.size());
    for (const auto& parameter : parameters) {
        std::vector<TypeConstraint> constraints;
        for (const std::string& constraintName : parameter.constraints) {
            std::optional<TypeConstraint> constraint;
            if (constraintName == "number" || constraintName == "numeric") {
                constraint = TypeConstraint::Numeric;
            } else if (constraintName == "equatable" ||
                       constraintName == "equality") {
                constraint = TypeConstraint::Equatable;
            }
            if (!constraint) {
                error(parameter.location,
                      "unknown generic constraint '" + constraintName +
                          "'; supported constraints are 'number' and 'equatable'",
                      zplus::DiagnosticCategory::Type);
                continue;
            }
            if (std::find(constraints.begin(), constraints.end(), *constraint) ==
                constraints.end()) {
                constraints.push_back(*constraint);
            }
        }

        parameter.bindingName = owner + "$type$" + parameter.name;
        Type type = Type::typeParameter(
            parameter.bindingName, parameter.name, std::move(constraints));
        orderedParameters.push_back(
            {type.name, parameter.name, type.constraints});
        if (!scope.emplace(parameter.name, std::move(type)).second) {
            error(parameter.location,
                  "duplicate generic type parameter '" + parameter.name + "'",
                  zplus::DiagnosticCategory::Type);
        }
    }
    genericTypeScopes_.push_back(std::move(scope));
    genericParameterScopes_.push_back(std::move(orderedParameters));
}

void Analyzer::popGenericTypeParameters() {
    if (!genericTypeScopes_.empty()) genericTypeScopes_.pop_back();
    if (!genericParameterScopes_.empty()) genericParameterScopes_.pop_back();
}

std::vector<GenericTypeParameter> Analyzer::activeGenericTypeParameters() const {
    std::vector<GenericTypeParameter> parameters;
    for (const auto& scope : genericParameterScopes_) {
        parameters.insert(parameters.end(), scope.begin(), scope.end());
    }
    return parameters;
}

const Type* Analyzer::findGenericTypeParameter(const std::string& name) const {
    for (auto scope = genericTypeScopes_.rbegin();
         scope != genericTypeScopes_.rend(); ++scope) {
        const auto found = scope->find(name);
        if (found != scope->end()) return &found->second;
    }
    return nullptr;
}


Analyzer::Analyzer()
    : currentReturnType_(Type::voidType()) {
}

bool Analyzer::analyze(
    const zplus::ast::Program& program
) {

    scopes_.clear();
    scopeIds_.clear();
    genericTypeScopes_.clear();
    genericParameterScopes_.clear();
    errors_.clear();
    warnings_.clear();
    builtinRegistry_.clear();
    nextBindingId_ = 0;
    nextScopeId_ = 0;
    languageSymbols_.clear();
    languageReferences_.clear();
    languageScopes_.clear();
    languageExpressions_.clear();

    userTypes_.clear();
    structDeclarations_.clear();
    classDeclarations_.clear();
    enumDeclarations_.clear();
    interruptVectors_.clear();
    currentClassName_.clear();
    moduleNamesByFile_.clear();
    privateTypeOwners_.clear();
    ambiguousPublicTypeNames_.clear();

    loopDepth_ = 0;
    functionDepth_ = 0;
    definiteAssignment_.clear();

    currentReturnType_ =
        Type::voidType();

    currentFunctionName_.clear();
    expectedExpressionType_.reset();

    enterScope();


    auto registerBuiltin = [this](
        const std::string& name,
        std::vector<Type> parameters,
        Type result,
        std::size_t requiredParameterCount,
        bool variadic,
        std::vector<GenericTypeParameter> genericParameters
    ) {
        Symbol symbol;
        symbol.name = name;
        symbol.originalName = name;
        symbol.type = Type::function(
            std::move(parameters), result, std::move(genericParameters));
        symbol.type.requiredParameterCount = requiredParameterCount;
        builtinRegistry_.add(name, symbol.type, variadic);
        symbol.isFunction = true;
        symbol.initialized = true;
        definiteAssignment_[symbol.bindingName] = true;
        symbol.isBuiltin = true;
        (void)declareSymbol(symbol);
    };
    auto declareBuiltin = [&registerBuiltin](
        const std::string& name,
        std::vector<Type> parameters,
        Type result
    ) {
        const std::size_t requiredParameterCount = parameters.size();
        registerBuiltin(name, std::move(parameters), std::move(result),
                        requiredParameterCount, false, {});
    };
    auto declareOptionalPromptBuiltin = [&registerBuiltin](
        const std::string& name,
        Type result
    ) {
        registerBuiltin(name, {Type::string()}, std::move(result), 0, false, {});
    };
    auto declareGenericOptionalPromptBuiltin = [&registerBuiltin](
        const std::string& name,
        const std::string& typeParameterId,
        const std::string& typeParameterName
    ) {
        registerBuiltin(
            name,
            {Type::string()},
            Type::typeParameter(typeParameterId, typeParameterName),
            0,
            false,
            {{typeParameterId, typeParameterName, {}}});
    };
    auto declareVariadicBuiltin = [&registerBuiltin](
        const std::string& name,
        std::vector<Type> parameters,
        Type result,
        std::size_t minimumArgumentCount
    ) {
        registerBuiltin(name, std::move(parameters), std::move(result),
                        minimumArgumentCount, true, {});
    };
    const Type number = Type::number();
    const Type string = Type::string();
    const Type boolean = Type::boolean();
    const Type voidType = Type::voidType();
    const Type i32 = Type::i32();
    const Type usize = Type::usize();
    const Type u64 = Type::u64();
    const Type u32 = Type::u32();
    const Type u16 = Type::u16();
    const Type u8 = Type::u8();
    declareVariadicBuiltin("__zp_asm", {Type::unknown()}, voidType, 1);
    declareBuiltin("__zp_volatile_load_u8", {usize}, u8);
    declareBuiltin("__zp_volatile_load_u16", {usize}, u16);
    declareBuiltin("__zp_volatile_load_u32", {usize}, u32);
    declareBuiltin("__zp_volatile_load_u64", {usize}, u64);
    declareBuiltin("__zp_volatile_store_u8", {usize, u8}, voidType);
    declareBuiltin("__zp_volatile_store_u16", {usize, u16}, voidType);
    declareBuiltin("__zp_volatile_store_u32", {usize, u32}, voidType);
    declareBuiltin("__zp_volatile_store_u64", {usize, u64}, voidType);
    declareBuiltin("__zp_port_in_u8", {u16}, u8);
    declareBuiltin("__zp_port_in_u16", {u16}, u16);
    declareBuiltin("__zp_port_in_u32", {u16}, u32);
    declareBuiltin("__zp_port_out_u8", {u16, u8}, voidType);
    declareBuiltin("__zp_port_out_u16", {u16, u16}, voidType);
    declareBuiltin("__zp_port_out_u32", {u16, u32}, voidType);
    declareBuiltin("__zp_halt", {}, voidType);
    declareBuiltin("__zp_cli", {}, voidType);
    declareBuiltin("__zp_sti", {}, voidType);
    declareBuiltin("__zp_mfence", {}, voidType);
    declareBuiltin("__zp_lfence", {}, voidType);
    declareBuiltin("__zp_sfence", {}, voidType);
    declareBuiltin("__zp_invlpg", {usize}, voidType);
    declareBuiltin("__zp_rdtsc", {}, u64);
    declareBuiltin("__zp_cpuid", {u32, u32, usize}, voidType);
    declareBuiltin("__zp_atomic_load_u64", {usize, u32}, u64);
    declareBuiltin("__zp_atomic_store_u64", {usize, u64, u32}, voidType);
    declareBuiltin("__zp_atomic_exchange_u64", {usize, u64, u32}, u64);
    declareBuiltin("__zp_atomic_compare_exchange_u64",
                   {usize, usize, u64, u32, u32}, u8);
    declareBuiltin("__zp_atomic_fetch_add_u64", {usize, u64, u32}, u64);
    declareBuiltin("__zp_atomic_fetch_sub_u64", {usize, u64, u32}, u64);
    declareBuiltin("__zp_atomic_fetch_and_u64", {usize, u64, u32}, u64);
    declareBuiltin("__zp_atomic_fetch_or_u64", {usize, u64, u32}, u64);
    declareBuiltin("__zp_atomic_fetch_xor_u64", {usize, u64, u32}, u64);
    declareBuiltin("__zp_memcpy", {usize, usize, usize}, usize);
    declareBuiltin("__zp_memmove", {usize, usize, usize}, usize);
    declareBuiltin("__zp_memset", {usize, u8, usize}, usize);
    declareBuiltin("__zp_memcmp", {usize, usize, usize}, i32);
    declareBuiltin("__zp_raw_alloc", {usize}, Type::pointer(u8));
    declareBuiltin("__zp_raw_free", {Type::pointer(u8)}, voidType);
    declareBuiltin("__zp_raw_realloc", {Type::pointer(u8), usize}, Type::pointer(u8));
    declareBuiltin("__zp_raw_aligned_alloc",
                   {usize, usize}, Type::pointer(u8));
    declareBuiltin("__zp_ptr_to_usize", {Type::pointer(u8)}, usize);
    declareBuiltin("__zp_ptr_from_usize", {usize}, Type::pointer(u8));
    declareVariadicBuiltin("say", {Type::unknown()}, voidType, 1);
    declareVariadicBuiltin("printz", {Type::unknown()}, voidType, 1);
    declareVariadicBuiltin("printm", {Type::unknown()}, voidType, 1);
    declareVariadicBuiltin("println", {Type::unknown()}, voidType, 0);
    declareVariadicBuiltin("print", {Type::unknown()}, voidType, 0);
    declareBuiltin("time", {}, number);
    declareGenericOptionalPromptBuiltin("read", "builtin.read.T", "T");
    declareOptionalPromptBuiltin("read_number", number);
    declareOptionalPromptBuiltin("read_integer", number);
    declareOptionalPromptBuiltin("read_boolean", boolean);
    declareBuiltin("string", {string}, string);
    declareBuiltin("to_string", {number}, string);
    declareBuiltin("__zgraphics_createWindow", {string, number, number}, number);
    declareBuiltin("__zgraphics_framebufferCreate",
        {number, number, string}, number);
    declareBuiltin("__zgraphics_framebufferDestroy", {number}, boolean);
    declareBuiltin("__zgraphics_framebufferWidth", {number}, number);
    declareBuiltin("__zgraphics_framebufferHeight", {number}, number);
    declareBuiltin("__zgraphics_framebufferByteLength", {number}, number);
    declareBuiltin("__zgraphics_framebufferSetPixel",
        {number, number, number, string}, boolean);
    declareBuiltin("__zgraphics_framebufferGetPixel",
        {number, number, number}, string);
    declareBuiltin("__zgraphics_framebufferClear", {number, string}, voidType);
    declareBuiltin("__zgraphics_framebufferDrawLine",
        {number, number, number, number, number, string, number}, voidType);
    declareBuiltin("__zgraphics_framebufferDrawRectangle",
        {number, number, number, number, number, string, boolean, number},
        voidType);
    declareBuiltin("__zgraphics_framebufferDrawCircle",
        {number, number, number, number, string, boolean, number}, voidType);
    declareBuiltin("__zgraphics_framebufferDrawEllipse",
        {number, number, number, number, number, string, boolean, number},
        voidType);
    declareBuiltin("__zgraphics_framebufferReadByte", {number, number}, number);
    declareBuiltin("__zgraphics_framebufferWriteByte",
        {number, number, number}, voidType);
    declareBuiltin("__zgraphics_framebufferPresent",
        {number, number}, voidType);
    const Type element = Type::typeParameter("T");
    const Type elements = Type::array(element);
    declareBuiltin("length", {elements}, number);
    declareBuiltin("push", {elements, element}, voidType);
    declareBuiltin("pop", {elements}, element);
    declareBuiltin("clear", {elements}, voidType);
    declareBuiltin("insert", {elements, number, element}, voidType);
    declareBuiltin("remove", {elements, number}, element);
    declareBuiltin("contains", {elements, element}, boolean);
    declareBuiltin("__zmemory_heapUsed", {}, number);
    declareBuiltin("__zmemory_heapObjects", {}, number);
    declareBuiltin("__zmemory_collect", {}, voidType);
    declareBuiltin("__zmemory_collectionCount", {}, number);
    declareBuiltin("__zmemory_setThreshold", {number}, voidType);
    for (const char* operation : {
             "abs", "round", "floor", "ceil", "sqrt", "sin", "cos", "tan",
             "asin", "acos", "atan", "log", "log10", "exp"}) {
        declareBuiltin(std::string("__zstdlib_math_") + operation, {number}, number);
    }
    for (const char* operation : {"min", "max", "pow"}) {
        declareBuiltin(std::string("__zstdlib_math_") + operation, {number, number}, number);
    }
    declareBuiltin("__zstdlib_math_pi", {}, number);
    declareBuiltin("__zstdlib_math_e", {}, number);
    for (const char* operation : {"upper", "lower", "trim", "trimStart", "trimEnd", "reverse"}) {
        declareBuiltin(std::string("__zstdlib_string_") + operation, {string}, string);
    }
    for (const char* operation : {"contains", "startsWith", "endsWith"}) {
        declareBuiltin(std::string("__zstdlib_string_") + operation,
                       {string, string}, boolean);
    }
    declareBuiltin("__zstdlib_string_replace", {string, string, string}, string);
    declareBuiltin("__zstdlib_string_substring", {string, number, number}, string);
    declareBuiltin("__zstdlib_string_repeat", {string, number}, string);
    declareBuiltin("__zstdlib_string_length", {string}, number);
    declareBuiltin("__zstdlib_string_indexOf", {string, string}, number);
    declareBuiltin("__zstdlib_string_lastIndexOf", {string, string}, number);
    declareBuiltin("__zstdlib_string_split", {string, string}, Type::array(string));
    declareBuiltin("__zstdlib_string_join", {Type::array(string), string}, string);
    declareBuiltin("__zstdlib_string_byteLength", {string}, number);
    declareBuiltin("__zstdlib_string_isValidUtf8", {string}, boolean);
    declareBuiltin("__zstdlib_string_byteOffsetOf", {string, number}, number);
    declareBuiltin("__zstdlib_string_codePointAt", {string, number}, number);
    declareBuiltin("__zstdlib_string_fromCodePoint", {number}, string);
    declareBuiltin("__zstdlib_string_isAscii", {string}, boolean);
    declareBuiltin("__zstdlib_string_toAscii", {string}, string);
    declareBuiltin("__zstdlib_string_slice", {string, number, number}, string);
    declareBuiltin("__zstdlib_string_count", {string, string}, number);
    for (const char* operation : {"padStart", "padEnd"}) {
        declareBuiltin(std::string("__zstdlib_string_") + operation,
                       {string, number, string}, string);
    }
    for (const char* operation : {"insert", "remove"}) {
        declareBuiltin(std::string("__zstdlib_string_") + operation,
                       {string, number, operation == std::string("insert") ? string : number}, string);
    }
    declareBuiltin("__zstdlib_string_compare", {string, string}, number);
    for (const char* operation : {"equalsIgnoreCase", "isWhitespace", "isNumeric", "isAlphabetic", "regexMatches"}) {
        const bool binary = std::string(operation) == "equalsIgnoreCase" ||
                            std::string(operation) == "regexMatches";
        declareBuiltin(std::string("__zstdlib_string_") + operation,
                       binary ? std::vector<Type>{string, string}
                              : std::vector<Type>{string}, boolean);
    }
    declareBuiltin("__zstdlib_string_normalize", {string, string}, string);
    declareBuiltin("__zstdlib_string_regexFind", {string, string}, string);
    declareBuiltin("__zstdlib_string_regexGroup", {string, string, number}, string);
    declareBuiltin("__zstdlib_string_regexReplace", {string, string, string}, string);
    declareBuiltin("__zstdlib_string_regexReplaceFirst", {string, string, string}, string);
    for (const char* operation : {"hexEncode", "hexDecode", "base64Encode", "base64Decode",
                                  "urlEncode", "urlDecode", "jsonEscape", "jsonUnescape"}) {
        declareBuiltin(std::string("__zstdlib_string_") + operation, {string}, string);
    }
    declareBuiltin("__zstdlib_string_formatNumber", {number, number}, string);
    declareBuiltin("__zstdlib_string_formatInteger", {number, number}, string);
    for (const char* operation : {"sum", "average", "min", "max"}) {
        declareBuiltin(std::string("__zstdlib_collections_") + operation,
                       {Type::array(number)}, number);
    }
    for (const char* operation : {"reverse", "sort", "unique"}) {
        declareBuiltin(std::string("__zstdlib_collections_") + operation,
                       {Type::array(number)}, Type::array(number));
    }
    declareBuiltin("__zstdlib_collections_contains", {Type::array(number), number}, boolean);
    declareBuiltin("__zstdlib_collections_count", {Type::array(number), number}, number);
    declareBuiltin("__zstdlib_collections_first", {Type::array(number)}, number);
    declareBuiltin("__zstdlib_collections_last", {Type::array(number)}, number);
    declareBuiltin("__zstdlib_collections_isEmpty", {Type::array(number)}, boolean);
    declareBuiltin("__zstdlib_random_integer", {number, number}, number);
    declareBuiltin("__zstdlib_random_number", {number, number}, number);
    declareBuiltin("__zstdlib_random_boolean", {}, boolean);
    declareBuiltin("__zstdlib_random_choice", {Type::array(number)}, number);
    declareBuiltin("__zstdlib_random_shuffle", {Type::array(number)}, Type::array(number));
    declareBuiltin("__zstdlib_random_seed", {number}, voidType);
    for (const char* operation : {"normalize", "extension", "filename", "directory",
                                  "absolute", "isAbsolute"}) {
        declareBuiltin(std::string("__zstdlib_path_") + operation,
                       {string}, operation == std::string("isAbsolute") ? boolean : string);
    }
    declareBuiltin("__zstdlib_path_join", {string, string}, string);
    declareBuiltin("__zstdlib_file_read", {string}, string);
    declareBuiltin("__zstdlib_file_readLines", {string}, Type::array(string));
    declareBuiltin("__zstdlib_file_write", {string, string}, voidType);
    declareBuiltin("__zstdlib_file_writeLines", {string, Type::array(string)}, voidType);
    declareBuiltin("__zstdlib_file_append", {string, string}, voidType);
    for (const char* operation : {"exists", "delete", "createDirectory", "isDirectory"}) {
        declareBuiltin(std::string("__zstdlib_file_") + operation, {string}, boolean);
    }
    declareBuiltin("__zstdlib_file_scheduleDeleteOnReboot", {string}, boolean);
    declareBuiltin("__zstdlib_file_listDirectory", {string}, Type::array(string));
    declareBuiltin("__zstdlib_file_size", {string}, number);
    declareBuiltin("__zstdlib_file_copyFile", {string, string, boolean}, boolean);
    declareBuiltin("__zstdlib_file_moveFile", {string, string, boolean}, boolean);
    declareBuiltin("__zstdlib_file_removeEmptyDirectory", {string}, boolean);
    declareBuiltin("__zstdlib_crypto_sha256File", {string}, string);
    declareBuiltin("__zstdlib_process_run",
        {string, Type::array(string), string, number}, string);
    for (const char* operation : {"platform", "architecture", "osVersion", "executablePath"}) {
        declareBuiltin(std::string("__zstdlib_system_") + operation, {}, string);
    }
    declareBuiltin("__zstdlib_system_availableSpace", {string}, number);
    declareBuiltin("__zstdlib_system_selectFolder", {string, string}, string);
    declareBuiltin("__zstdlib_system_messageBox",
        {string, string, string, string}, number);
    declareBuiltin("__zstdlib_registry_read", {string, string}, string);
    declareBuiltin("__zstdlib_registry_valueKind", {string, string}, string);
    declareBuiltin("__zstdlib_registry_write",
        {string, string, string, string}, boolean);
    declareBuiltin("__zstdlib_registry_deleteValue", {string, string}, boolean);
    declareBuiltin("__zstdlib_system_createShortcut",
        {string, string, string, string}, boolean);
    declareBuiltin("__zstdlib_system_shortcutTarget", {string}, string);
    declareBuiltin("__zstdlib_system_shortcutArguments", {string}, string);
    declareBuiltin("__zstdlib_system_removeShortcutIfMatches",
        {string, string, string}, boolean);
    declareBuiltin("__zstdlib_env_get", {string}, string);
    declareBuiltin("__zstdlib_env_set", {string, string}, voidType);
    declareBuiltin("__zstdlib_env_exists", {string}, boolean);
    declareBuiltin("__zstdlib_env_homeDirectory", {}, string);
    declareBuiltin("__zstdlib_env_currentDirectory", {}, string);
    declareBuiltin("__zstdlib_time_now", {}, number);
    declareBuiltin("__zstdlib_time_monotonic", {}, number);
    declareBuiltin("__zstdlib_time_elapsedSince", {number}, number);
    declareBuiltin("__zstdlib_time_format", {number, string}, string);
    declareBuiltin("__zstdlib_time_parse", {string, string}, number);
    for (const char* part : {"year", "month", "day", "hour", "minute", "second"}) {
        declareBuiltin(std::string("__zstdlib_time_") + part, {number}, number);
    }
    declareBuiltin("__zstdlib_time_sleep", {number}, voidType);
    declareBuiltin("__zstdlib_args_count", {}, number);
    declareBuiltin("__zstdlib_args_get", {number}, string);
    declareBuiltin("__zstdlib_args_has", {string}, boolean);
    declareBuiltin("__zstdlib_args_all", {}, Type::array(string));
    for (const char* operation : {"debug", "info", "warning", "error"}) {
        declareBuiltin(std::string("__zstdlib_log_") + operation, {string}, voidType);
    }
    declareBuiltin("__zstdlib_log_setLevel", {string}, voidType);
    declareBuiltin("__zstdlib_log_setOutput", {string}, voidType);
    declareBuiltin("__zjson_valid", {string}, boolean);
    declareBuiltin("__zjson_compact", {string}, string);
    declareBuiltin("__zjson_quote", {string}, string);
    declareBuiltin("__zjson_get", {string, string}, string);
    declareBuiltin("__zjson_getString", {string, string}, string);
    declareBuiltin("__zjson_getNumber", {string, string}, number);
    declareBuiltin("__zjson_getBoolean", {string, string}, boolean);
    declareBuiltin("__zjson_arrayLength", {string, string}, number);
    declareBuiltin("__zjson_arrayGet", {string, string, number}, string);
    declareBuiltin("__zjson_kind", {string, string}, string);
    declareBuiltin("__zdata_csv_parse", {string, string}, string);
    declareBuiltin("__zdata_csv_serialize", {string, string}, string);
    declareBuiltin("__zdata_csv_parseWithHeaders", {string, string}, string);
    declareBuiltin("__zdata_csv_field", {string, string}, string);
    declareBuiltin("__zdata_binary_length", {string}, number);
    declareBuiltin("__zdata_binary_readInteger", {string, number, number, boolean, boolean}, number);
    declareBuiltin("__zdata_binary_writeInteger", {string, number, number, number, boolean}, string);
    declareBuiltin("__zdata_binary_slice", {string, number, number}, string);
    declareBuiltin("__zdata_binary_append", {string, string}, string);
    declareBuiltin("__zdata_binary_insert", {string, number, string}, string);
    declareBuiltin("__zdata_binary_remove", {string, number, number}, string);
    declareBuiltin("__zdata_binary_copy", {string}, string);
    declareBuiltin("__zdata_binary_compare", {string, string}, number);
    declareBuiltin("__zdata_binary_toHex", {string}, string);
    declareBuiltin("__zdata_binary_fromHex", {string}, string);
    declareBuiltin("__zdata_binary_toBase64", {string}, string);
    declareBuiltin("__zdata_binary_fromBase64", {string}, string);
    declareBuiltin("__zdata_binary_readFloat", {string, number, number, boolean}, number);
    declareBuiltin("__zdata_binary_writeFloat", {string, number, number, number, boolean}, string);
    declareBuiltin("__zdata_xml_valid", {string}, boolean);
    declareBuiltin("__zdata_xml_rootName", {string}, string);
    declareBuiltin("__zdata_xml_children", {string, string}, string);
    declareBuiltin("__zdata_xml_findAll", {string, string}, string);
    declareBuiltin("__zdata_xml_text", {string, string}, string);
    declareBuiltin("__zdata_xml_attribute", {string, string, string}, string);
    declareBuiltin("__zdata_xml_create", {string}, string);
    declareBuiltin("__zdata_xml_setAttribute", {string, string, string, string}, string);
    declareBuiltin("__zdata_xml_appendElement", {string, string, string, string}, string);
    declareBuiltin("__zdata_xml_removeAttribute", {string, string, string}, string);
    declareBuiltin("__zdata_xml_serialize", {string}, string);
    declareBuiltin("__zdata_compression_compress", {string, string, number}, string);
    declareBuiltin("__zdata_compression_decompress", {string, string, number}, string);
    declareBuiltin("__zdata_archive_list", {string}, string);
    declareBuiltin("__zdata_archive_read", {string, string, number}, string);
    declareBuiltin("__zdata_archive_add", {string, string, string, boolean}, voidType);
    declareBuiltin("__zdata_archive_remove", {string, string}, boolean);
    declareBuiltin("__zdata_archive_extract", {string, string, string, boolean, number}, voidType);
    declareBuiltin("__zhttp_serverCreate", {string, number}, number);
    declareBuiltin("__zhttp_serverStart", {number}, boolean);
    declareBuiltin("__zhttp_serverRunning", {number}, boolean);
    declareBuiltin("__zhttp_serverPort", {number}, number);
    declareBuiltin("__zhttp_serverNext", {number, number}, string);
    declareBuiltin("__zhttp_serverRespond", {number, number, number, string, string}, boolean);
    declareBuiltin("__zhttp_serverRespondBinary",
        {number, number, number, string, string}, boolean);
    declareBuiltin("__zhttp_serverStop", {number}, voidType);
    declareBuiltin("__zhttp_serverConfigure", {number, number, number}, voidType);
    declareBuiltin("__zhttp_configureCors", {number, string, string, string}, voidType);
    declareBuiltin("__zhttp_routeParams", {string, string}, string);
    declareBuiltin("__zhttp_queryValue", {string, string}, string);
    declareBuiltin("__zhttp_requestHeader", {string, string}, string);
    declareBuiltin("__zhttp_clientRequest",
        {string, string, string, string, number}, string);
    declareBuiltin("__zhttp_clientRequestBinary",
        {string, string, string, string, number}, string);
    declareBuiltin("__zweb_urlEncode", {string}, string);
    declareBuiltin("__zweb_urlDecode", {string}, string);
    declareBuiltin("__zweb_parseUrl", {string}, string);
    declareBuiltin("__zweb_buildUrl",
        {string, string, string, string, string, string}, string);
    declareBuiltin("__zweb_parseForm", {string}, string);
    declareBuiltin("__zweb_parseCookies", {string}, string);
    declareBuiltin("__zweb_cookieHeader",
        {string, string, number, string, string, boolean, boolean, string}, string);
    declareBuiltin("__zweb_cookieHeaderExpires",
        {string, string, number, string, string, string, boolean, boolean, string}, string);
    declareBuiltin("__zweb_securityHeaders", {string}, string);
    declareBuiltin("__zweb_routeAdd", {string, string, string, string}, string);
    declareBuiltin("__zweb_routeGroup", {string, string}, string);
    declareBuiltin("__zweb_routeMatch", {string, string, string}, string);
    declareBuiltin("__zweb_routeAddConfigured",
        {string, string, string, string, string, string}, string);
    declareBuiltin("__zweb_routeUrl", {string, string, string}, string);
    declareBuiltin("__zweb_response", {number, string, string}, string);
    declareBuiltin("__zweb_jsonResponse", {number, string, string}, string);
    declareBuiltin("__zweb_parseJsonBody", {string}, string);
    declareBuiltin("__zweb_notFoundResponse", {string}, string);
    declareBuiltin("__zweb_methodNotAllowedResponse", {string, string}, string);
    declareBuiltin("__zweb_mimeType", {string}, string);
    declareBuiltin("__zweb_staticFile", {string, string, number}, string);
    declareBuiltin("__zweb_respondFile",
        {number, number, number, string, string, string, number}, boolean);
    declareBuiltin("__zweb_respondStatic",
        {number, number, number, string, string, string, string, number, string}, boolean);
    declareBuiltin("__zweb_parseMultipart", {string, number}, string);
    declareBuiltin("__zweb_saveUpload",
        {string, number, string, string, number}, string);
    declareBuiltin("__zweb_validateForm", {string, string}, string);
    declareBuiltin("__zweb_formHas", {string, string}, boolean);
    declareBuiltin("__zweb_formNumber", {string, string}, number);
    declareBuiltin("__zweb_loadTemplate", {string, string, number}, string);
    declareBuiltin("__zweb_renderTemplate", {string, string}, string);
    declareBuiltin("__zweb_middlewareUse", {string, string, string}, string);
    declareBuiltin("__zweb_middlewareBefore", {string, string}, string);
    declareBuiltin("__zweb_middlewareAfter", {string, string, string}, string);
    declareBuiltin("__zweb_sessionStoreCreate", {}, number);
    declareBuiltin("__zweb_sessionStoreClose", {number}, voidType);
    declareBuiltin("__zweb_sessionCreate", {number, number}, string);
    declareBuiltin("__zweb_sessionSet", {number, string, string, string}, boolean);
    declareBuiltin("__zweb_sessionGet", {number, string, string}, string);
    declareBuiltin("__zweb_sessionHas", {number, string, string}, boolean);
    declareBuiltin("__zweb_sessionInvalidate", {number, string}, boolean);
    declareBuiltin("__zweb_sessionRotate", {number, string, number}, string);
    declareBuiltin("__zweb_sessionCsrfToken", {number, string}, string);
    declareBuiltin("__zweb_sessionValidateCsrf", {number, string, string}, boolean);
    declareBuiltin("__zweb_sessionCookie",
        {string, string, number, boolean, string}, string);
    declareBuiltin("__zsqlite_open", {string}, number);
    declareBuiltin("__zsqlite_close", {number}, voidType);
    declareBuiltin("__zsqlite_execute", {number, string, string}, number);
    declareBuiltin("__zsqlite_query", {number, string, string}, string);
    declareBuiltin("__zsqlite_changes", {number}, number);
    declareBuiltin("__zaudio_initialize", {}, voidType);
    declareBuiltin("__zaudio_initialized", {}, boolean);
    declareBuiltin("__zaudio_shutdown", {}, voidType);
    declareBuiltin("__zaudio_loadMusic", {string}, number);
    declareBuiltin("__zaudio_loadSound", {string}, number);
    declareBuiltin("__zaudio_unload", {number}, voidType);
    declareBuiltin("__zaudio_unloadAll", {}, voidType);
    declareBuiltin("__zaudio_play", {number}, voidType);
    declareBuiltin("__zaudio_pause", {number}, voidType);
    declareBuiltin("__zaudio_resume", {number}, voidType);
    declareBuiltin("__zaudio_stop", {number}, voidType);
    declareBuiltin("__zaudio_isPlaying", {number}, boolean);
    declareBuiltin("__zaudio_isPaused", {number}, boolean);
    declareBuiltin("__zaudio_isStopped", {number}, boolean);
    declareBuiltin("__zaudio_setVolume", {number, number}, voidType);
    declareBuiltin("__zaudio_getVolume", {number}, number);
    declareBuiltin("__zaudio_setLooping", {number, boolean}, voidType);
    declareBuiltin("__zaudio_isLooping", {number}, boolean);
    declareBuiltin("__zaudio_setPlaybackPosition", {number, number}, voidType);
    declareBuiltin("__zaudio_getPlaybackPosition", {number}, number);
    declareBuiltin("__zaudio_getDuration", {number}, number);
    declareBuiltin("__zaudio_setMasterVolume", {number}, voidType);
    declareBuiltin("__zaudio_getMasterVolume", {}, number);
    declareBuiltin("__zaudio_mute", {}, voidType);
    declareBuiltin("__zaudio_unmute", {}, voidType);
    declareBuiltin("__zaudio_isMuted", {}, boolean);
    declareBuiltin("__zaudio_deviceCount", {}, number);
    declareBuiltin("__zaudio_deviceName", {number}, string);
    declareBuiltin("__zaudio_defaultDevice", {}, string);
    declareBuiltin("__zaudio_selectDevice", {string}, voidType);
    declareBuiltin("__zphysics_createWorld", {number, number}, number);
    declareBuiltin("__zphysics_destroyWorld", {number}, voidType);
    declareBuiltin("__zphysics_setGravity", {number, number, number}, voidType);
    declareBuiltin("__zphysics_getGravityX", {number}, number);
    declareBuiltin("__zphysics_getGravityY", {number}, number);
    declareBuiltin("__zphysics_setFixedTimeStep", {number, number}, voidType);
    declareBuiltin("__zphysics_setIterations", {number, number}, voidType);
    declareBuiltin("__zphysics_setPaused", {number, boolean}, voidType);
    declareBuiltin("__zphysics_isPaused", {number}, boolean);
    declareBuiltin("__zphysics_update", {number, number}, voidType);
    declareBuiltin("__zphysics_bodyCount", {number}, number);
    declareBuiltin("__zphysics_shapeCount", {number}, number);
    declareBuiltin("__zphysics_contactCount", {number}, number);
    declareBuiltin("__zphysics_createBody", {number, string, number, number}, number);
    declareBuiltin("__zphysics_destroyBody", {number}, voidType);
    declareBuiltin("__zphysics_setPosition", {number, number, number}, voidType);
    declareBuiltin("__zphysics_getPositionX", {number}, number);
    declareBuiltin("__zphysics_getPositionY", {number}, number);
    declareBuiltin("__zphysics_setRotation", {number, number}, voidType);
    declareBuiltin("__zphysics_getRotation", {number}, number);
    declareBuiltin("__zphysics_setVelocity", {number, number, number}, voidType);
    declareBuiltin("__zphysics_getVelocityX", {number}, number);
    declareBuiltin("__zphysics_getVelocityY", {number}, number);
    declareBuiltin("__zphysics_setAngularVelocity", {number, number}, voidType);
    declareBuiltin("__zphysics_getAngularVelocity", {number}, number);
    declareBuiltin("__zphysics_setMass", {number, number}, voidType);
    declareBuiltin("__zphysics_getMass", {number}, number);
    declareBuiltin("__zphysics_setLinearDamping", {number, number}, voidType);
    declareBuiltin("__zphysics_setAngularDamping", {number, number}, voidType);
    declareBuiltin("__zphysics_applyForce", {number, number, number}, voidType);
    declareBuiltin("__zphysics_applyImpulse", {number, number, number}, voidType);
    declareBuiltin("__zphysics_applyTorque", {number, number}, voidType);
    declareBuiltin("__zphysics_createCircle", {number, number, number}, number);
    declareBuiltin("__zphysics_createBox", {number, number, number, number}, number);
    declareBuiltin("__zphysics_createPolygon", {number, number, string}, number);
    declareBuiltin("__zphysics_createSegment",
        {number, number, number, number, number, number}, number);
    declareBuiltin("__zphysics_destroyShape", {number}, voidType);
    declareBuiltin("__zphysics_setCollisionCategory", {number, number}, voidType);
    declareBuiltin("__zphysics_setCollisionMask", {number, number}, voidType);
    declareBuiltin("__zphysics_setSensor", {number, boolean}, voidType);
    declareBuiltin("__zphysics_setFriction", {number, number}, voidType);
    declareBuiltin("__zphysics_setRestitution", {number, number}, voidType);
    declareBuiltin("__zphysics_setDensity", {number, number}, voidType);
    declareBuiltin("__zphysics_isTouching", {number, number}, boolean);
    declareBuiltin("__zphysics_collisionStarted", {number, number, number}, boolean);
    declareBuiltin("__zphysics_collisionEnded", {number, number, number}, boolean);
    declareBuiltin("__zphysics_createDistanceJoint",
        {number, number, number, number}, number);
    declareBuiltin("__zphysics_createRevoluteJoint",
        {number, number, number, number, number}, number);
    declareBuiltin("__zphysics_createWeldJoint",
        {number, number, number, number, number}, number);
    declareBuiltin("__zphysics_createMouseJoint",
        {number, number, number, number, number}, number);
    declareBuiltin("__zphysics_setMouseJointTarget", {number, number, number}, voidType);
    declareBuiltin("__zphysics_destroyJoint", {number}, voidType);
    declareBuiltin("__zphysics_raycast",
        {number, number, number, number, number}, number);
    declareBuiltin("__zphysics_raycastFraction", {number}, number);
    declareBuiltin("__zphysics_raycastPointX", {number}, number);
    declareBuiltin("__zphysics_raycastPointY", {number}, number);
    declareBuiltin("__zphysics_raycastNormalX", {number}, number);
    declareBuiltin("__zphysics_raycastNormalY", {number}, number);
    declareBuiltin("__zphysics_pointQuery", {number, number, number}, number);
    declareBuiltin("__zphysics_areaQuery",
        {number, number, number, number, number}, number);
    declareBuiltin("__zphysics_queryBodyAt", {number, number}, number);
    declareBuiltin("__zphysics_setQueryFilter", {number, number, number}, voidType);
    declareBuiltin("__zgraphics_numberText", {number}, string);
    declareBuiltin("__zgraphics_setPosition", {number, number, number}, voidType);
    declareBuiltin("__zgraphics_resize", {number, number, number}, voidType);
    declareBuiltin("__zgraphics_setTitle", {number, string}, voidType);
    declareBuiltin("__zgraphics_setBackground", {number, string}, voidType);
    declareBuiltin("__zgraphics_show", {number}, voidType);
    declareBuiltin("__zgraphics_hide", {number}, voidType);
    declareBuiltin("__zgraphics_minimize", {number}, voidType);
    declareBuiltin("__zgraphics_maximize", {number}, voidType);
    declareBuiltin("__zgraphics_restore", {number}, voidType);
    declareBuiltin("__zgraphics_focus", {number}, voidType);
    declareBuiltin("__zgraphics_close", {number}, voidType);
    declareBuiltin("__zgraphics_isOpen", {number}, boolean);
    declareBuiltin("__zgraphics_run", {number}, number);
    declareBuiltin("__zgraphics_drawText", {number, string, number, number, string, number}, voidType);
    declareBuiltin("__zgraphics_drawImage",
                   {number, string, number, number, number, number}, voidType);
    declareBuiltin("__zgraphics_drawLine",
                   {number, number, number, number, number, string, number}, voidType);
    declareBuiltin("__zgraphics_drawRectangle",
                   {number, number, number, number, number, string, boolean, number}, voidType);
    declareBuiltin("__zgraphics_drawCircle",
                   {number, number, number, number, string, boolean, number}, voidType);
    declareBuiltin("__zgraphics_drawEllipse",
                   {number, number, number, number, number, string, boolean, number}, voidType);
    declareBuiltin("__zgraphics_clear", {number}, voidType);
    declareBuiltin("__zgraphics_pollEvent", {number}, number);
    declareBuiltin("__zgraphics_waitEvent", {number}, number);
    declareBuiltin("__zgraphics_eventX", {number}, number);
    declareBuiltin("__zgraphics_eventY", {number}, number);
    declareBuiltin("__zgraphics_eventKey", {number}, number);
    declareBuiltin("__zgraphics_eventText", {number}, string);
    declareBuiltin("__zgraphics_update", {number}, voidType);
    declareBuiltin("__zgraphics_setTargetFPS", {number, number}, voidType);
    declareBuiltin("__zgraphics_deltaTimeMs", {number}, number);
    declareBuiltin("__zgraphics_framesPerSecond", {number}, number);
    declareBuiltin("__zgraphics_keyDown", {number, number}, boolean);
    declareBuiltin("__zgraphics_keyPressed", {number, number}, boolean);
    declareBuiltin("__zgraphics_keyReleased", {number, number}, boolean);
    declareBuiltin("__zgraphics_mouseX", {number}, number);
    declareBuiltin("__zgraphics_mouseY", {number}, number);
    declareBuiltin("__zgraphics_mouseButtonDown", {number, number}, boolean);
    declareBuiltin("__zgraphics_mouseButtonPressed", {number, number}, boolean);
    declareBuiltin("__zgraphics_mouseButtonReleased", {number, number}, boolean);


    predeclareTypes(
        program.statements
    );
    predeclareFunctions(
        program.statements
    );


    for (const auto& statement :
         program.statements) {

        if (statement) {
            analyzeStatement(
                *statement
            );
        }
    }

    exitScope();

    return errors_.empty();
}


void Analyzer::predeclareTypes(
    const std::vector<zplus::ast::Stmt>& statements
) {

    const auto recordType = [this](const std::string& id,
                                   const std::string& name,
                                   const std::string& kind,
                                   const Type& type,
                                   const zplus::ast::Location& location,
                                   const std::string& moduleName,
                                   bool isPublic) {
        languageSymbols_.push_back({
            id, name, kind, typeName(type), {}, {}, moduleName,
            location.sourceFile,
            scopeIds_.empty() ? 0 : scopeIds_.back(),
            location.line, location.column, isPublic, false, false
        });
    };

    std::unordered_map<std::string, std::size_t> publicTypeCounts;
    for (const auto& statement : statements) {
        if (!statement) continue;
        const zplus::ast::Statement* declaration = statement.get();
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }
        if (const auto* structure =
                as<zplus::ast::StructDeclaration>(declaration);
            structure && !structure->moduleName.empty() && structure->isPublic) {
            ++publicTypeCounts[structure->name];
        }
        if (const auto* klass =
                as<zplus::ast::ClassDeclaration>(declaration);
            klass && !klass->moduleName.empty() && klass->isPublic) {
            ++publicTypeCounts[klass->name];
        }
        if (const auto* enumeration =
                as<zplus::ast::EnumDeclaration>(declaration);
            enumeration && !enumeration->moduleName.empty() && enumeration->isPublic) {
            ++publicTypeCounts[enumeration->name];
        }
    }

    for (const auto& statement :
         statements) {

        if (!statement) {
            continue;
        }

        const zplus::ast::Statement* declaration = statement.get();
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }

        if (const auto* node =
                as<
                    zplus::ast::StructDeclaration
                >(declaration)) {

            const std::string key = node->moduleName.empty()
                ? node->name
                : node->moduleName + "::" + node->name;
            structDeclarations_[key] = node;
            pushGenericTypeParameters(node->genericParameters, key);
            std::vector<Type> genericArguments;
            genericArguments.reserve(node->genericParameters.size());
            for (const auto& parameter : node->genericParameters) {
                if (const Type* resolved =
                        findGenericTypeParameter(parameter.name)) {
                    genericArguments.push_back(*resolved);
                }
            }
            const Type declarationType = Type::custom(key, genericArguments);
            node->resolvedType = declarationType;
            recordType("type:" + key, node->name, "struct", declarationType,
                       node->nameLocation, node->moduleName,
                       node->moduleName.empty() || node->isPublic);
            popGenericTypeParameters();
            if (!userTypes_.emplace(key, declarationType).second) {
                error(*node, "duplicate type declaration '" + node->name + "'");
            }
            if (!node->moduleName.empty()) {
                moduleNamesByFile_[node->location.sourceFile] = node->moduleName;
                if (node->isPublic && publicTypeCounts[node->name] == 1) {
                    structDeclarations_[node->name] = node;
                    if (!userTypes_.emplace(node->name, declarationType).second) {
                        error(*node, "duplicate type declaration '" + node->name + "'");
                    }
                } else if (!node->isPublic) {
                    privateTypeOwners_[node->name] = node->moduleName;
                } else {
                    ambiguousPublicTypeNames_.insert(node->name);
                }
            }

            continue;
        }

        if (const auto* node =
                as<
                    zplus::ast::ClassDeclaration
                >(declaration)) {

            const std::string key = node->moduleName.empty()
                ? node->name
                : node->moduleName + "::" + node->name;
            classDeclarations_[key] = node;
            pushGenericTypeParameters(node->genericParameters, key);
            std::vector<Type> genericArguments;
            genericArguments.reserve(node->genericParameters.size());
            for (const auto& parameter : node->genericParameters) {
                if (const Type* resolved =
                        findGenericTypeParameter(parameter.name)) {
                    genericArguments.push_back(*resolved);
                }
            }
            const Type declarationType = Type::custom(key, genericArguments);
            node->resolvedType = declarationType;
            recordType("type:" + key, node->name, "class", declarationType,
                       node->nameLocation, node->moduleName,
                       node->moduleName.empty() || node->isPublic);
            popGenericTypeParameters();
            if (!userTypes_.emplace(key, declarationType).second) {
                error(*node, "duplicate type declaration '" + node->name + "'");
            }
            if (!node->moduleName.empty()) {
                moduleNamesByFile_[node->location.sourceFile] = node->moduleName;
                if (node->isPublic && publicTypeCounts[node->name] == 1) {
                    classDeclarations_[node->name] = node;
                    if (!userTypes_.emplace(node->name, declarationType).second) {
                        error(*node, "duplicate type declaration '" + node->name + "'");
                    }
                } else if (!node->isPublic) {
                    privateTypeOwners_[node->name] = node->moduleName;
                } else {
                    ambiguousPublicTypeNames_.insert(node->name);
                }
            }

            continue;
        }

        if (const auto* node =
                as<
                    zplus::ast::EnumDeclaration
                >(declaration)) {

            const std::string key = node->moduleName.empty()
                ? node->name
                : node->moduleName + "::" + node->name;
            enumDeclarations_[key] = node;
            recordType("type:" + key, node->name, "enum", Type::custom(key),
                       node->nameLocation, node->moduleName,
                       node->moduleName.empty() || node->isPublic);
            if (!userTypes_.emplace(key, Type::custom(key)).second) {
                error(*node, "duplicate type declaration '" + node->name + "'");
            }
            if (!node->moduleName.empty()) {
                moduleNamesByFile_[node->location.sourceFile] = node->moduleName;
                if (node->isPublic && publicTypeCounts[node->name] == 1) {
                    enumDeclarations_[node->name] = node;
                    if (!userTypes_.emplace(node->name, Type::custom(key)).second) {
                        error(*node, "duplicate type declaration '" + node->name + "'");
                    }
                } else if (!node->isPublic) {
                    privateTypeOwners_[node->name] = node->moduleName;
                } else {
                    ambiguousPublicTypeNames_.insert(node->name);
                }
            }
        }
    }
}


void Analyzer::predeclareFunctions(
    const std::vector<zplus::ast::Stmt>& statements
) {

    for (const auto& statement :
         statements) {

        if (!statement) {
            continue;
        }

        const zplus::ast::Statement* declaration = statement.get();
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }

        const auto* function =
            as<
                zplus::ast::FunctionDeclaration
            >(declaration);

        if (!function) {
            if (const auto* namespaceNode =
                    as<zplus::ast::NamespaceDeclaration>(declaration)) {
                predeclareFunctions(namespaceNode->body);
            }
            continue;
        }

        const std::string functionName = function->internalName.empty()
            ? function->name
            : function->internalName;
        pushGenericTypeParameters(
            function->genericParameters, functionName);
        std::vector<Type> parameters;

        for (const auto& parameter :
             function->parameters) {

            if (
                parameter &&
                parameter->type
            ) {

                parameters.push_back(
                    resolveType(
                        *parameter->type
                    )
                );

            } else {

                parameters.push_back(
                    Type::unknown()
                );
            }
        }

        Type returnType =
            function->returnType
                ? resolveType(
                    *function->returnType
                )
                : Type::voidType();

        Symbol symbol;
        symbol.name = function->internalName.empty()
            ? function->name
            : function->internalName;
        symbol.originalName = function->name;
        symbol.moduleName = function->moduleName;
        symbol.sourceFile = function->location.sourceFile;
        function->bindingName = symbol.name;
        symbol.bindingName = function->bindingName;
        symbol.kind = function->ownerClass.empty() ? "function" : "method";
        symbol.ownerType = function->ownerClass;
        symbol.declarationLocation = function->nameLocation;
        symbol.isPublic = function->moduleName.empty() || function->isPublic;

        symbol.type =
            Type::function(
                std::move(parameters),
                returnType,
                activeGenericTypeParameters()
            );
        symbol.type.requiredParameterCount = 0;
        for (const auto& parameter : function->parameters) {
            if (parameter && parameter->defaultValue) {
                break;
            }
            ++symbol.type.requiredParameterCount;
        }

        symbol.isFunction = true;
        symbol.initialized = true;

        if (!declareSymbol(symbol)) {

            error(
                *function,
                "duplicate declaration '" +
                function->name +
                "'"
            );
        }

        if (!function->moduleName.empty() && function->isPublic) {
            std::size_t publicNameCount = 0;
            for (const auto& candidate : statements) {
                const auto* other = candidate
                    ? as<zplus::ast::FunctionDeclaration>(candidate.get())
                    : nullptr;
                if (other && other->isPublic &&
                    other->name == function->name) {
                    ++publicNameCount;
                }
            }
            if (publicNameCount == 1) {
                Symbol alias = symbol;
                alias.name = function->name;
                const Symbol* existing = findSymbol(alias.name);
                if ((!existing || !existing->isBuiltin) &&
                    !declareSymbol(alias)) {
                    error(*function, "ambiguous unqualified public function '" +
                                         function->name + "'");
                }
            }
        }
        function->resolvedType = symbol.type;
        popGenericTypeParameters();
    }
}


void Analyzer::analyzeStatement(
    const zplus::ast::Statement& statement
) {

    currentModuleName_ =
        moduleNameForFile(statement.location.sourceFile);

    if (
        const auto* node =
            as<
                zplus::ast::StartStatement
            >(&statement)
    ) {

        analyzeStart(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::VariableDeclaration
            >(&statement)
    ) {

        analyzeVariable(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::AssignmentStatement
            >(&statement)
    ) {

        analyzeAssignmentStatement(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ExpressionStatement
            >(&statement)
    ) {

        analyzeExpressionStatement(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ReturnStatement
            >(&statement)
    ) {

        analyzeReturn(*node);
        return;
    }

    if (const auto* node = as<zplus::ast::ThrowStatement>(&statement)) {
        analyzeThrow(*node);
        return;
    }

    if (const auto* node = as<zplus::ast::TryStatement>(&statement)) {
        analyzeTry(*node);
        return;
    }

    if (const auto* node = as<zplus::ast::DeferStatement>(&statement)) {
        analyzeDefer(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::IfStatement
            >(&statement)
    ) {

        analyzeIf(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::WhileStatement
            >(&statement)
    ) {

        analyzeWhile(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ForStatement
            >(&statement)
    ) {

        analyzeFor(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::RepeatStatement
            >(&statement)
    ) {

        analyzeRepeat(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::BreakStatement
            >(&statement)
    ) {

        analyzeBreak(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ContinueStatement
            >(&statement)
    ) {

        analyzeContinue(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::FunctionDeclaration
            >(&statement)
    ) {

        analyzeFunction(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::SwitchStatement
            >(&statement)
    ) {

        analyzeSwitch(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::StructDeclaration
            >(&statement)
    ) {

        analyzeStruct(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ClassDeclaration
            >(&statement)
    ) {

        analyzeClass(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::EnumDeclaration
            >(&statement)
    ) {

        analyzeEnum(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::NamespaceDeclaration
            >(&statement)
    ) {

        analyzeNamespace(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ImportDeclaration
            >(&statement)
    ) {

        analyzeImport(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::UseDeclaration
            >(&statement)
    ) {
        analyzeUse(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::ExportDeclaration
            >(&statement)
    ) {

        analyzeExport(*node);
        return;
    }

    if (
        const auto* node =
            as<
                zplus::ast::BlockStatement
            >(&statement)
    ) {
        if (node->isUnsafe) ++unsafeDepth_;
        analyzeBlock(node->statements);
        if (node->isUnsafe) --unsafeDepth_;
        return;
    }

    error(
        statement,
        "unsupported statement"
    );
}

void Analyzer::analyzeThrow(
    const zplus::ast::ThrowStatement& statement
) {
    if (currentInterruptFunction_) {
        error(statement, "interrupt handlers cannot throw or use exception handling",
              zplus::DiagnosticCategory::Semantic);
        return;
    }
    if (!statement.value) {
        error(statement, "throw requires an error value");
        return;
    }
    expressionType(*statement.value);
}

void Analyzer::analyzeTry(
    const zplus::ast::TryStatement& statement
) {
    if (currentInterruptFunction_) {
        error(statement, "interrupt handlers cannot throw or use exception handling",
              zplus::DiagnosticCategory::Semantic);
        return;
    }
    const DefiniteAssignmentState before =
        snapshotDefiniteAssignment();
    enterScope(&statement.tryBody);
    analyzeBlock(statement.tryBody);
    exitScope();
    DefiniteAssignmentState tryState =
        snapshotDefiniteAssignment();

    restoreDefiniteAssignment(before);
    enterScope(&statement.catchBody);
    Symbol errorSymbol;
    errorSymbol.name = statement.catchName;
    errorSymbol.originalName = statement.catchName;
    errorSymbol.type = Type::custom("Error");
    errorSymbol.isConst = true;
    errorSymbol.initialized = true;
    errorSymbol.bindingName = createBindingName();
    definiteAssignment_[errorSymbol.bindingName] = true;
    statement.catchBindingName = errorSymbol.bindingName;
    declareSymbol(errorSymbol);
    analyzeBlock(statement.catchBody);
    exitScope();
    DefiniteAssignmentState catchState =
        snapshotDefiniteAssignment();
    mergeDefiniteAssignment(tryState, catchState);
}

void Analyzer::analyzeDefer(
    const zplus::ast::DeferStatement& statement
) {
    for (const auto& deferredStatement : statement.body) {
        const auto* expressionStatement = deferredStatement
            ? as<zplus::ast::ExpressionStatement>(deferredStatement.get())
            : nullptr;
        const auto* call = expressionStatement && expressionStatement->expression
            ? as<zplus::ast::CallExpression>(expressionStatement->expression.get())
            : nullptr;
        if (!call || !as<zplus::ast::Identifier>(call->callee.get())) {
            const std::string message =
                "defer blocks accept only direct named function-call statements";
            if (deferredStatement) error(*deferredStatement, message);
            else error(statement, message);
            return;
        }
    }
    enterScope(&statement.body, &statement.location);
    analyzeBlock(statement.body);
    exitScope();
}


void Analyzer::analyzeStart(
    const zplus::ast::StartStatement& statement
) {

    enterScope(&statement.body, &statement.location);
    predeclareTypes(statement.body);
    predeclareFunctions(statement.body);

    analyzeBlock(
        statement.body
    );


    exitScope();
}


void Analyzer::analyzeBlock(
    const std::vector<zplus::ast::Stmt>& statements
) {

    for (const auto& statement :
         statements) {

        if (statement) {
            analyzeStatement(
                *statement
            );
        }
    }
}

Analyzer::ControlFlowOutcome Analyzer::analyzeControlFlow(
        const zplus::ast::Statement& statement
    ) {
        if (dynamic_cast<const zplus::ast::ReturnStatement*>(&statement)) {
            return ControlFlowOutcome::Returns;
        }
        if (dynamic_cast<const zplus::ast::ThrowStatement*>(&statement)) {
            return ControlFlowOutcome::Throws;
        }
        if (dynamic_cast<const zplus::ast::BreakStatement*>(&statement)) {
            return ControlFlowOutcome::Breaks;
        }
        if (dynamic_cast<const zplus::ast::ContinueStatement*>(&statement)) {
            return ControlFlowOutcome::Continues;
        }
        if (const auto* block =
                dynamic_cast<const zplus::ast::BlockStatement*>(&statement)) {
            return analyzeControlFlowBlock(block->statements);
        }
        if (const auto* conditional =
                dynamic_cast<const zplus::ast::IfStatement*>(&statement)) {
            const ControlFlowOutcome thenOutcome =
                analyzeControlFlowBlock(conditional->thenBody);
            if (!conditional->hasElse) return ControlFlowOutcome::Normal;
            const ControlFlowOutcome elseOutcome =
                analyzeControlFlowBlock(conditional->elseBody);
            if (thenOutcome == ControlFlowOutcome::Normal ||
                elseOutcome == ControlFlowOutcome::Normal) {
                return ControlFlowOutcome::Normal;
            }
            if (thenOutcome == ControlFlowOutcome::Returns ||
                elseOutcome == ControlFlowOutcome::Returns) {
                return ControlFlowOutcome::Returns;
            }
            return thenOutcome != ControlFlowOutcome::Normal
                ? thenOutcome
                : elseOutcome;
        }
        if (const auto* tryStatement =
                dynamic_cast<const zplus::ast::TryStatement*>(&statement)) {
            const ControlFlowOutcome tryOutcome =
                analyzeControlFlowBlock(tryStatement->tryBody);
            const ControlFlowOutcome catchOutcome =
                analyzeControlFlowBlock(tryStatement->catchBody);
            if (tryOutcome == ControlFlowOutcome::Normal ||
                catchOutcome == ControlFlowOutcome::Normal) {
                return ControlFlowOutcome::Normal;
            }
            if (tryOutcome == ControlFlowOutcome::Returns ||
                catchOutcome == ControlFlowOutcome::Returns) {
                return ControlFlowOutcome::Returns;
            }
            return tryOutcome != ControlFlowOutcome::Normal
                ? tryOutcome
                : catchOutcome;
        }
        if (dynamic_cast<const zplus::ast::RepeatStatement*>(&statement)) {
            return ControlFlowOutcome::Normal;
        }
        if (const auto* whileStatement =
                dynamic_cast<const zplus::ast::WhileStatement*>(&statement)) {
            const auto* condition =
                as<zplus::ast::Literal>(whileStatement->condition.get());
            if (condition &&
                condition->kind == zplus::ast::Literal::Kind::Boolean &&
                condition->value == "true") {
                const ControlFlowOutcome bodyOutcome =
                    analyzeControlFlowBlock(whileStatement->body);
                if (bodyOutcome == ControlFlowOutcome::Returns ||
                    bodyOutcome == ControlFlowOutcome::Throws) {
                    return bodyOutcome;
                }
            }
            return ControlFlowOutcome::Normal;
        }
        if (const auto* forStatement =
                dynamic_cast<const zplus::ast::ForStatement*>(&statement)) {
            if (!forStatement->condition) {
                const ControlFlowOutcome bodyOutcome =
                    analyzeControlFlowBlock(forStatement->body);
                if (bodyOutcome == ControlFlowOutcome::Returns ||
                    bodyOutcome == ControlFlowOutcome::Throws) {
                    return bodyOutcome;
                }
            }
            return ControlFlowOutcome::Normal;
        }
        if (const auto* switchStatement =
                dynamic_cast<const zplus::ast::SwitchStatement*>(&statement)) {
            if (!switchStatement->hasDefault) return ControlFlowOutcome::Normal;
            for (const auto& caseNode : switchStatement->cases) {
                if (!caseNode) continue;
                const ControlFlowOutcome caseOutcome =
                    analyzeControlFlowBlock(caseNode->body);
                if (caseOutcome == ControlFlowOutcome::Normal ||
                    caseOutcome == ControlFlowOutcome::Breaks ||
                    caseOutcome == ControlFlowOutcome::Continues) {
                    return ControlFlowOutcome::Normal;
                }
            }
            const ControlFlowOutcome defaultOutcome =
                analyzeControlFlowBlock(switchStatement->defaultBody);
            if (defaultOutcome == ControlFlowOutcome::Normal) {
                return ControlFlowOutcome::Normal;
            }
            if (defaultOutcome == ControlFlowOutcome::Returns) {
                return ControlFlowOutcome::Returns;
            }
            return defaultOutcome;
        }
        return ControlFlowOutcome::Normal;
    }

Analyzer::ControlFlowOutcome Analyzer::analyzeControlFlowBlock(
        const std::vector<zplus::ast::Stmt>& statements
    ) {
        for (const auto& statement : statements) {
            if (!statement) continue;
            const ControlFlowOutcome outcome =
                analyzeControlFlow(*statement);
            if (outcome != ControlFlowOutcome::Normal) return outcome;
        }
        return ControlFlowOutcome::Normal;
    }


void Analyzer::analyzeVariable(
    const zplus::ast::VariableDeclaration& statement
) {

    if (scopes_.empty()) {
        enterScope();
    }

    const std::string symbolName = statement.internalName.empty()
        ? statement.name
        : statement.internalName;
    statement.bindingName = statement.internalName.empty()
        ? createBindingName()
        : statement.internalName;
    if (findSymbol(symbolName) != nullptr) {

        // Shadowing is allowed; duplicate names are rejected within a scope.
        const auto& scope =
            scopes_.back();

        if (
            scope.find(symbolName) != scope.end()
        ) {

            error(
                statement,
                "duplicate declaration '" +
                statement.name +
                "'"
            );

            return;
        }
    }

    Type declaredType =
        statement.type
            ? resolveType(
                *statement.type
            )
            : Type::unknown();

    const std::optional<Type> previousExpectedType = expectedExpressionType_;
    if (statement.type) expectedExpressionType_ = declaredType;
    Type valueType =
        statement.initializer
            ? expressionType(*statement.initializer)
            : Type::unknown();
    expectedExpressionType_ = previousExpectedType;

    if (statement.isGlobal && declaredType.kind == TypeKind::Custom) {
        const auto declaration = structDeclarations_.find(declaredType.name);
        if (declaration != structDeclarations_.end() &&
            declaration->second && declaration->second->nativeLayout) {
            error(statement,
                  "native-layout structs cannot be stored as global values; "
                  "use pointer-backed storage",
                  zplus::DiagnosticCategory::Type);
        }
    }

    if (
        statement.initializer &&
        statement.type &&
        !isAssignable(
            declaredType,
            valueType
        )
    ) {

        error(
            statement,
            "cannot initialize '" +
            statement.name +
            "' with type '" +
            typeName(valueType) +
            "'; expected '" +
            typeName(declaredType) +
            "'"
        );
    }

    Type finalType =
        statement.type
            ? declaredType
            : valueType;
    if (finalType.kind == TypeKind::Function &&
        valueType.kind == TypeKind::Function &&
        valueType.isClosureFunction) {
        finalType = valueType;
    }
    statement.resolvedType = finalType;

    Symbol symbol;

    symbol.name =
        symbolName;
    symbol.bindingName = statement.bindingName;
    symbol.originalName = statement.name;
    symbol.moduleName = statement.moduleName;
    symbol.sourceFile = statement.location.sourceFile;
    symbol.kind = statement.isGlobal ? "global" : "variable";
    symbol.declarationLocation = statement.nameLocation;
    symbol.isPublic = statement.moduleName.empty() || statement.isPublic;

    symbol.type =
        finalType;

    symbol.isConst =
        statement.isConst;

    symbol.initialized =
        statement.initializer != nullptr;

    if (!statement.initializer && declaredType.kind == TypeKind::Custom) {
        const auto declaration = structDeclarations_.find(declaredType.name);
        if (declaration != structDeclarations_.end()) {
            bool allFieldsDefaulted = true;
            for (const auto& field : declaration->second->fields) {
                if (field && !field->defaultValue) {
                    allFieldsDefaulted = false;
                    break;
                }
            }
            if (allFieldsDefaulted) {
                symbol.initialized = true;
            }
        }
    }

    if (symbol.initialized) {
        definiteAssignment_[symbol.bindingName] = true;
    } else {
        definiteAssignment_[symbol.bindingName] = false;
    }

    if (!declareSymbol(symbol)) {

        error(
            statement,
            "duplicate declaration '" +
            statement.name +
            "'"
        );
        return;
    }

    if (!statement.moduleName.empty() && statement.isPublic) {
        std::size_t publicNameCount = 0;
        for (const auto& scope : scopes_) {
            for (const auto& [key, candidate] : scope) {
                if (!candidate.moduleName.empty() &&
                    candidate.originalName == statement.name &&
                    candidate.isPublic) {
                    ++publicNameCount;
                }
            }
        }
        if (publicNameCount == 1) {
            Symbol alias = symbol;
            alias.name = statement.name;
            const Symbol* existing = findSymbol(alias.name);
            if ((!existing || !existing->isBuiltin) &&
                !declareSymbol(alias)) {
                error(statement, "ambiguous unqualified public declaration '" +
                                     statement.name + "'");
            }
        }
    }
}


void Analyzer::analyzeAssignmentStatement(
    const zplus::ast::AssignmentStatement& statement
) {

    if (
        !statement.target ||
        !statement.value
    ) {
        error(
            statement,
            "invalid assignment statement"
        );

        return;
    }

    Type target =
        targetType(
            *statement.target
        );

    if (statement.operatorType != zplus::TokenType::Equal) {
        const auto* identifier =
            as<zplus::ast::Identifier>(statement.target.get());
        if (identifier) {
        if (const Symbol* symbol = findSymbol(identifier->name);
            symbol && !isDefinitelyAssigned(*symbol)) {
            error(*identifier,
                  "variable '" + identifier->name +
                      "' is used before it has been initialized",
                  zplus::DiagnosticCategory::Type);
        }
        }
    }

    const auto* arrayValue =
        as<zplus::ast::ArrayExpression>(statement.value.get());
    const std::optional<Type> previousExpectedType = expectedExpressionType_;
    if ((arrayValue && arrayValue->elements.empty() &&
         target.kind == TypeKind::Array) ||
        target.kind == TypeKind::Int ||
        (target.kind >= TypeKind::I8 && target.kind <= TypeKind::USize)) {
        expectedExpressionType_ = target;
    }
    Type value =
        expressionType(
            *statement.value
        );
    expectedExpressionType_ = previousExpectedType;

    if (statement.operatorType != zplus::TokenType::Equal &&
        isIntegerType(target.kind)) {
        const Type promoted = commonIntegerType(target, value);
        if (isUnknown(promoted) ||
            integerWidthBits(value.kind) > integerWidthBits(target.kind)) {
            error(statement,
                  "compound assignment would narrow or mix signedness; convert "
                  "the value explicitly",
                  zplus::DiagnosticCategory::Type);
        }
    }

    if (!isAssignable(target, value)) {

        error(
            statement,
            "cannot assign type '" +
            typeName(value) +
            "' to '" +
            typeName(target) +
            "'"
        );
    }

    if (
        const auto* identifier =
            as<
                zplus::ast::Identifier
            >(statement.target.get())
    ) {

        Symbol* symbol =
            findSymbol(
                identifier->name
            );

        if (!symbol) {

            error(
                *identifier,
                "undefined variable '" +
                identifier->name +
                "'"
            );

            return;
        }

        if (symbol->isConst) {

            error(
                *identifier,
                "cannot assign to constant '" +
                identifier->name +
                "'"
            );

            return;
        }

        symbol->initialized = true;
        markDefinitelyAssigned(*symbol);
    }
}


void Analyzer::analyzeExpressionStatement(
    const zplus::ast::ExpressionStatement& statement
) {

    if (statement.expression) {

        expressionType(
            *statement.expression
        );
    }
}


void Analyzer::analyzeReturn(
    const zplus::ast::ReturnStatement& statement
) {

    if (!insideFunction()) {

        error(
            statement,
            "'return' is only valid inside a function"
        );

        return;
    }

    const std::optional<Type> previousExpectedType = expectedExpressionType_;
    if (statement.value) expectedExpressionType_ = currentReturnType_;
    Type actual =
        statement.value
            ? expressionType(*statement.value)
            : Type::voidType();
    expectedExpressionType_ = previousExpectedType;

    if (
        !isAssignable(
            currentReturnType_,
            actual
        )
    ) {

        error(
            statement,
            "function '" +
            currentFunctionName_ +
            "' returns '" +
            typeName(currentReturnType_) +
            "' but this return provides '" +
            typeName(actual) +
            "'"
        );
    }
}


void Analyzer::analyzeIf(
    const zplus::ast::IfStatement& statement
) {

    if (!statement.condition) {

        error(
            statement,
            "if statement requires a condition"
        );

    } else {

        Type condition =
            expressionType(
                *statement.condition
            );

        if (
            !isBoolean(condition) &&
            !isUnknown(condition)
        ) {

            error(
                *statement.condition,
                "if condition must be boolean"
            );
        }
    }

    const DefiniteAssignmentState before =
        snapshotDefiniteAssignment();

    enterScope(&statement.thenBody);
    analyzeBlock(statement.thenBody);
    exitScope();
    DefiniteAssignmentState thenState =
        snapshotDefiniteAssignment();

    if (statement.hasElse) {
        restoreDefiniteAssignment(before);
        enterScope(&statement.elseBody);
        analyzeBlock(statement.elseBody);
        exitScope();
        DefiniteAssignmentState elseState =
            snapshotDefiniteAssignment();
        mergeDefiniteAssignment(thenState, elseState);
    } else {
        mergeDefiniteAssignment(thenState, before);
    }
}


void Analyzer::analyzeWhile(
    const zplus::ast::WhileStatement& statement
) {

    if (statement.condition) {

        Type condition =
            expressionType(
                *statement.condition
            );

        if (
            !isBoolean(condition) &&
            !isUnknown(condition)
        ) {

            error(
                *statement.condition,
                "while condition must be boolean"
            );
        }
    }

    const DefiniteAssignmentState before =
        snapshotDefiniteAssignment();
    ++loopDepth_;

    enterScope(&statement.body, &statement.location);

    analyzeBlock(
        statement.body
    );

    exitScope();

    --loopDepth_;
    restoreDefiniteAssignment(before);
}


void Analyzer::analyzeRepeat(
    const zplus::ast::RepeatStatement& statement
) {

    if (!statement.count) {

        error(
            statement,
            "repeat requires a count"
        );

    } else {

        Type count =
            expressionType(
                *statement.count
            );

        if (
            !isNumeric(count) &&
            !isUnknown(count)
        ) {

            error(
                *statement.count,
                "repeat count must be a number"
            );
        }
    }

    const DefiniteAssignmentState before =
        snapshotDefiniteAssignment();
    ++loopDepth_;

    enterScope(&statement.body, &statement.location);

    analyzeBlock(
        statement.body
    );

    exitScope();

    --loopDepth_;
    restoreDefiniteAssignment(before);
}


void Analyzer::analyzeFor(
    const zplus::ast::ForStatement& statement
) {

    enterScope(&statement.body, &statement.location);

    if (statement.initializer) {

        analyzeStatement(
            *statement.initializer
        );
    }

    const DefiniteAssignmentState beforeBody =
        snapshotDefiniteAssignment();

    if (statement.condition) {

        Type condition =
            expressionType(
                *statement.condition
            );

        if (
            !isBoolean(condition) &&
            !isUnknown(condition)
        ) {

            error(
                *statement.condition,
                "for condition must be boolean"
            );
        }
    }

    if (statement.increment) {

        expressionType(
            *statement.increment
        );
    }

    ++loopDepth_;

    analyzeBlock(
        statement.body
    );

    --loopDepth_;

    exitScope();
    restoreDefiniteAssignment(beforeBody);
}


void Analyzer::analyzeBreak(
    const zplus::ast::BreakStatement& statement
) {

    if (!insideLoop()) {

        error(
            statement,
            "'break' is only valid inside a loop"
        );
    }
}


void Analyzer::analyzeContinue(
    const zplus::ast::ContinueStatement& statement
) {

    if (!insideLoop()) {

        error(
            statement,
            "'continue' is only valid inside a loop"
        );
    }
}


void Analyzer::analyzeFunction(
    const zplus::ast::FunctionDeclaration& statement
) {

    const std::string symbolName = statement.internalName.empty()
        ? statement.name
        : statement.internalName;
    pushGenericTypeParameters(
        statement.genericParameters, symbolName);
    const Symbol* existing = findSymbol(symbolName);

    if (
        !existing
    ) {

        std::vector<Type> parameterTypes;

        for (const auto& parameter :
             statement.parameters) {

            parameterTypes.push_back(
                parameter && parameter->type
                    ? resolveType(
                        *parameter->type
                    )
                    : Type::unknown()
            );
        }

        Type returnType =
            statement.returnType
                ? resolveType(
                    *statement.returnType
                )
                : Type::voidType();

        Symbol symbol;
        symbol.name = statement.internalName.empty()
            ? statement.name
            : statement.internalName;
        symbol.originalName = statement.name;
        symbol.moduleName = statement.moduleName;
        symbol.sourceFile = statement.location.sourceFile;
        statement.bindingName = symbol.name;
        symbol.bindingName = statement.bindingName;
        symbol.kind = statement.ownerClass.empty() ? "function" : "method";
        symbol.ownerType = statement.ownerClass;
        symbol.declarationLocation = statement.nameLocation;
        symbol.isPublic = statement.moduleName.empty() || statement.isPublic;
        symbol.type = Type::function(
            std::move(parameterTypes), returnType,
            activeGenericTypeParameters(), statement.isInterrupt);
        if (statement.callingConvention == "systemv") {
            symbol.type.callingConvention =
                CallingConvention::SystemVAMD64;
        } else if (statement.callingConvention == "microsoft") {
            symbol.type.callingConvention =
                CallingConvention::MicrosoftX64;
        }
        symbol.type.requiredParameterCount = 0;
        for (const auto& parameter : statement.parameters) {
            if (parameter && parameter->defaultValue) {
                break;
            }
            ++symbol.type.requiredParameterCount;
        }
        symbol.isFunction = true;
        symbol.initialized = true;
        declareSymbol(symbol);
    }

    if (const Symbol* functionSymbol = findSymbol(symbolName)) {
        statement.resolvedType = functionSymbol->type;
    }

    const Type previousReturnType =
        currentReturnType_;

    const std::string previousFunction =
        currentFunctionName_;
    const std::string previousClass = currentClassName_;
    const bool previousInterruptFunction = currentInterruptFunction_;
    currentClassName_ = statement.ownerClass;

    currentReturnType_ =
        statement.returnType
            ? resolveType(
                *statement.returnType
            )
            : Type::voidType();

    if (statement.isInterrupt) {
        const auto hasHardwareErrorCode = [](std::uint16_t vector) {
            switch (vector) {
                case 8:
                case 10:
                case 11:
                case 12:
                case 13:
                case 14:
                case 17:
                case 21:
                case 29:
                case 30:
                    return true;
                default:
                    return false;
            }
        };
        if (functionDepth_ != 0) {
            error(statement,
                  "interrupt handlers must be declared at module scope",
                  zplus::DiagnosticCategory::Semantic);
        }
        if (!statement.ownerClass.empty()) {
            error(statement, "interrupt handlers cannot be class methods");
        }
        if (!statement.genericParameters.empty()) {
            error(statement, "interrupt handlers cannot be generic");
        }
        if (currentReturnType_.kind != TypeKind::Void) {
            error(statement, "interrupt handlers must return 'void'",
                  zplus::DiagnosticCategory::Type);
        }
        if (statement.parameters.size() > 1) {
            error(statement,
                  "interrupt handlers accept either no parameters or one u64 error code",
                  zplus::DiagnosticCategory::Type);
        }
        if (statement.interruptVector) {
            const bool inserted = interruptVectors_.emplace(
                *statement.interruptVector, statement.location).second;
            if (!inserted) {
                error(statement, "interrupt vector " +
                    std::to_string(*statement.interruptVector) +
                    " is already assigned to another handler");
            }
            const bool vectorHasErrorCode =
                hasHardwareErrorCode(*statement.interruptVector);
            const bool handlerTakesErrorCode = statement.parameters.size() == 1;
            if (vectorHasErrorCode != handlerTakesErrorCode) {
                error(statement,
                      vectorHasErrorCode
                          ? "interrupt vector requires one u64 hardware error-code parameter"
                          : "interrupt vector does not push a hardware error code; handler must take no parameters",
                      zplus::DiagnosticCategory::Type);
            }
        } else if (statement.parameters.size() == 1) {
            error(statement,
                  "an interrupt handler with an error-code parameter must declare its vector as 'interrupt(N) fn'",
                  zplus::DiagnosticCategory::Type);
        }
        for (const auto& parameter : statement.parameters) {
            if (!parameter) continue;
            const Type parameterType = parameter->type
                ? resolveType(*parameter->type) : Type::unknown();
            if (parameter->defaultValue || parameterType.kind != TypeKind::U64) {
                error(*parameter,
                      "interrupt handler's optional hardware error-code parameter must be u64 and have no default",
                      zplus::DiagnosticCategory::Type);
            }
        }
    }

    if (statement.name == "main" && statement.ownerClass.empty() &&
        statement.moduleName.empty()) {
        if (!statement.parameters.empty()) {
            error(statement, "entry function 'main' must not have parameters");
        }
        if (!statement.genericParameters.empty()) {
            error(statement, "entry function 'main' cannot be generic");
        }
        if (currentReturnType_.kind != zplus::semantic::TypeKind::Void &&
            currentReturnType_.kind != zplus::semantic::TypeKind::Number &&
            currentReturnType_.kind != zplus::semantic::TypeKind::Int) {
            error(statement,
                  "entry function 'main' must return 'void', 'number', or 'int'",
                  zplus::DiagnosticCategory::Type);
        }
    }

    currentFunctionName_ =
        statement.name;
    currentInterruptFunction_ = statement.isInterrupt;

    ++functionDepth_;

    enterScope(&statement.body, &statement.nameLocation);

    if (!statement.ownerClass.empty()) {
        Symbol receiver;
        receiver.name = "this";
        receiver.bindingName = "this";
        receiver.sourceFile = statement.location.sourceFile;
        std::vector<Type> receiverArguments;
        const auto ownerClass = classDeclarations_.find(statement.ownerClass);
        if (ownerClass != classDeclarations_.end() &&
            ownerClass->second->resolvedType) {
            receiverArguments = ownerClass->second->resolvedType->arguments;
        }
        receiver.type = Type::custom(
            statement.ownerClass, std::move(receiverArguments));
        receiver.initialized = true;
        declareSymbol(receiver);
    }


    bool hasDefaultParameter = false;
    for (const auto& parameter :
         statement.parameters) {

        if (!parameter) {
            continue;
        }

        if (parameter->defaultValue) {
            hasDefaultParameter = true;
        } else if (hasDefaultParameter) {
            error(
                *parameter,
                "parameters without defaults cannot follow parameters with defaults"
            );
        }

        Type parameterType =
            parameter->type
                ? resolveType(
                    *parameter->type
                )
                : Type::unknown();
        parameter->resolvedType = parameterType;

        parameter->bindingName = createBindingName();
        Symbol symbol;

        symbol.name =
            parameter->name;
        symbol.bindingName =
            parameter->bindingName;
        symbol.originalName = parameter->name;
        symbol.kind = "parameter";
        symbol.sourceFile = parameter->location.sourceFile;
        symbol.declarationLocation = parameter->location;

        symbol.type =
            parameterType;

        symbol.initialized = true;
        definiteAssignment_[symbol.bindingName] = true;

        symbol.isConst =
            parameter->isConst;

        if (!declareSymbol(symbol)) {

            error(
                *parameter,
                "duplicate parameter '" +
                parameter->name +
                "'"
            );
        }

        if (parameter->defaultValue) {
            const std::optional<Type> previousExpectedType =
                expectedExpressionType_;
            expectedExpressionType_ = parameterType;
            Type defaultType =
                expressionType(
                    *parameter->defaultValue
                );
            expectedExpressionType_ = previousExpectedType;

            if (
                !isAssignable(
                    parameterType,
                    defaultType
                )
            ) {

                error(
                    *parameter,
                    "default value for parameter '" +
                    parameter->name +
                    "' has type '" +
                    typeName(defaultType) +
                    "' but expected '" +
                    typeName(parameterType) +
                    "'"
                );
            }
        }
    }


    analyzeBlock(
        statement.body
    );
    if (insideFunction() &&
        !statement.body.empty() &&
        currentReturnType_.kind != TypeKind::Void &&
        currentReturnType_.kind != TypeKind::Unknown) {
        const ControlFlowOutcome outcome =
            analyzeControlFlowBlock(statement.body);
        if (outcome == ControlFlowOutcome::Normal) {
            error(statement,
                  "function '" + statement.name +
                      "' does not return a value on every control-flow path",
                  zplus::DiagnosticCategory::Semantic);
        }
    }

    exitScope();

    --functionDepth_;

    currentReturnType_ =
        previousReturnType;

    currentFunctionName_ =
        previousFunction;
    currentInterruptFunction_ = previousInterruptFunction;
    currentClassName_ = previousClass;
    popGenericTypeParameters();
}


void Analyzer::analyzeSwitch(
    const zplus::ast::SwitchStatement& statement
) {

    Type switchType =
        statement.expression
            ? expressionType(
                *statement.expression
            )
            : Type::unknown();

    const DefiniteAssignmentState before =
        snapshotDefiniteAssignment();
    DefiniteAssignmentState merged =
        before;
    bool haveCaseState = false;

    for (const auto& caseNode :
         statement.cases) {

        if (!caseNode) {
            continue;
        }

        if (caseNode->value) {

            Type caseType =
                expressionType(
                    *caseNode->value
                );

            if (
                !isAssignable(
                    switchType,
                    caseType
                ) &&
                !isAssignable(
                    caseType,
                    switchType
                )
            ) {

                error(
                    *caseNode,
                    "case value type '" +
                    typeName(caseType) +
                    "' does not match switch type '" +
                    typeName(switchType) +
                    "'"
                );
            }
        }

        enterScope(&caseNode->body, &caseNode->location);

        analyzeBlock(
            caseNode->body
        );

        exitScope();
        DefiniteAssignmentState caseState =
            snapshotDefiniteAssignment();
        if (!haveCaseState) {
            merged = caseState;
            haveCaseState = true;
        } else {
            mergeDefiniteAssignment(merged, caseState);
        }
        restoreDefiniteAssignment(before);
    }

    if (statement.hasDefault) {

        restoreDefiniteAssignment(before);
        enterScope(&statement.defaultBody, &statement.location);

        analyzeBlock(
            statement.defaultBody
        );

        exitScope();
        DefiniteAssignmentState defaultState =
            snapshotDefiniteAssignment();
        if (haveCaseState) {
            mergeDefiniteAssignment(merged, defaultState);
        } else {
            merged = defaultState;
        }
    } else if (haveCaseState) {
        mergeDefiniteAssignment(merged, before);
    }
    restoreDefiniteAssignment(merged);
}


void Analyzer::analyzeStruct(
    const zplus::ast::StructDeclaration& statement
) {

    const std::string declaredTypeName = statement.moduleName.empty()
        ? statement.name
        : statement.moduleName + "::" + statement.name;
    pushGenericTypeParameters(statement.genericParameters, declaredTypeName);
    std::unordered_set<std::string> fieldNames;
    bool optionalFieldSeen = false;
    const auto hasUnknownNominalType = [this](
        const auto& self, const Type& type) -> bool {
        if (type.kind == TypeKind::Custom && type.name != "Error" &&
            !userTypes_.contains(type.name)) {
            return true;
        }
        if (type.elementType && self(self, *type.elementType)) return true;
        for (const Type& argument : type.arguments) {
            if (self(self, argument)) return true;
        }
        return false;
    };
    for (const auto& field :
         statement.fields) {

        if (!field) {
            continue;
        }

        if (field->name.empty() || !fieldNames.insert(field->name).second) {
            error(*field, "duplicate or empty field name in struct '" +
                              statement.name + "'");
            continue;
        }

        if (field->defaultValue) {
            optionalFieldSeen = true;
        } else if (optionalFieldSeen) {
            error(*field,
                  "required fields must precede fields with default values");
        }

        if (field->type) {

            const Type fieldType = resolveType(*field->type);
            field->resolvedType = fieldType;
            if (hasUnknownNominalType(hasUnknownNominalType, fieldType)) {
                error(*field->type,
                      "unknown type '" + typeName(fieldType) +
                          "' for struct field '" + field->name + "'",
                      zplus::DiagnosticCategory::Type);
            }
            if (field->defaultValue) {
                const std::optional<Type> previousExpectedType =
                    expectedExpressionType_;
                expectedExpressionType_ = fieldType;
                const Type defaultType = expressionType(*field->defaultValue);
                expectedExpressionType_ = previousExpectedType;
                if (!isAssignable(fieldType, defaultType)) {
                    error(*field, "default value for field '" + field->name +
                                      "' has type '" + typeName(defaultType) +
                                      "', expected '" + typeName(fieldType) + "'");
                }
                if (!as<zplus::ast::Literal>(field->defaultValue.get())) {
                    error(*field,
                          "struct field defaults must currently be literals");
                }
            }
        } else if (field->defaultValue) {
            field->resolvedType = expressionType(*field->defaultValue);
            if (!as<zplus::ast::Literal>(field->defaultValue.get())) {
                error(*field,
                      "struct field defaults must currently be literals");
            }
        } else {
            error(*field, "struct field '" + field->name +
                              "' requires a type or default value",
                  zplus::DiagnosticCategory::Type);
        }
        languageSymbols_.push_back({
            "member:" + declaredTypeName + "." + field->name,
            field->name, "field",
            field->resolvedType ? typeName(*field->resolvedType) : "unknown",
            {}, declaredTypeName, statement.moduleName, field->location.sourceFile,
            scopeIds_.empty() ? 0 : scopeIds_.back(),
            field->location.line, field->location.column,
            statement.moduleName.empty() || statement.isPublic, false, false
        });
    }
    popGenericTypeParameters();
}


void Analyzer::analyzeClass(
    const zplus::ast::ClassDeclaration& statement
) {

    const std::string declaredTypeName = statement.moduleName.empty()
        ? statement.name
        : statement.moduleName + "::" + statement.name;
    pushGenericTypeParameters(statement.genericParameters, declaredTypeName);
    std::unordered_set<std::string> memberNames;
    for (const auto& field :
         statement.fields) {

        if (!field) {
            continue;
        }

        if (!memberNames.insert(field->name).second) {
            error(*field, "duplicate class member '" + field->name + "'");
        }

        if (field->type) {

            const Type fieldType = resolveType(
                *field->type
            );
            field->resolvedType = fieldType;
            if (field->initializer) {
                const Type initializerType = expressionType(*field->initializer);
                if (!isAssignable(fieldType, initializerType)) {
                    error(*field, "initializer for class field '" + field->name +
                                      "' has type '" + typeName(initializerType) +
                                      "', expected '" + typeName(fieldType) + "'");
                }
            }
        } else if (field->initializer) {
            field->resolvedType = expressionType(*field->initializer);
        }

        if (field->initializer) {

            const auto* literal =
                as<zplus::ast::Literal>(field->initializer.get());
            if (!literal) {
                error(*field, "class field initializers must be literals");
            }
        } else if (!field->type) {
            error(*field, "class field '" + field->name +
                              "' requires a type or initializer");
        }
        languageSymbols_.push_back({
            "member:" + declaredTypeName + "." + field->name,
            field->name, "field",
            field->resolvedType ? typeName(*field->resolvedType) : "unknown",
            {}, declaredTypeName, statement.moduleName, field->location.sourceFile,
            scopeIds_.empty() ? 0 : scopeIds_.back(),
            field->location.line, field->location.column,
            field->visibility == zplus::ast::MemberVisibility::Public, false, false
        });
    }

    for (const auto& method :
         statement.methods) {

        if (method) {
            if (!memberNames.insert(method->name).second) {
                error(*method, "duplicate class member '" + method->name + "'");
            }
            analyzeFunction(
                *method
            );
        }
    }
    popGenericTypeParameters();
}


void Analyzer::analyzeEnum(
    const zplus::ast::EnumDeclaration& statement
) {

    std::unordered_set<std::string> memberNames;
    std::int64_t nextValue = 0;
    for (const auto& value :
         statement.values) {

        if (!value) continue;

        if (!memberNames.insert(value->name).second) {
            error(*value, "duplicate enum member '" + value->name + "'");
        }

        if (value->value) {
            std::int64_t explicitValue = 0;
            if (!parseEnumInteger(*value->value, explicitValue)) {
                error(*value,
                      "enum values must be integer literals in the exactly "
                      "representable range -9007199254740991 through "
                      "9007199254740991",
                      zplus::DiagnosticCategory::Type);
                value->resolvedValue = 0;
                continue;
            }
            value->resolvedValue = explicitValue;
            nextValue = explicitValue + 1;
        } else if (nextValue > kMaxExactEnumValue) {
            error(*value,
                  "automatic enum value exceeds the exactly representable "
                  "integer range",
                  zplus::DiagnosticCategory::Type);
            value->resolvedValue = 0;
        } else {
            value->resolvedValue = nextValue;
            ++nextValue;
        }
        languageSymbols_.push_back({
            "member:" + (statement.moduleName.empty()
                ? statement.name : statement.moduleName + "::" + statement.name) +
                "." + value->name,
            value->name, "enumMember", typeName(Type::custom(statement.name)),
            {}, statement.moduleName.empty() ? statement.name
                : statement.moduleName + "::" + statement.name,
            statement.moduleName, value->location.sourceFile,
            scopeIds_.empty() ? 0 : scopeIds_.back(),
            value->location.line, value->location.column,
            statement.moduleName.empty() || statement.isPublic, true, false
        });
    }
}


void Analyzer::analyzeNamespace(
    const zplus::ast::NamespaceDeclaration& statement
) {

    enterScope(&statement.body, &statement.location);
    predeclareTypes(statement.body);
    predeclareFunctions(statement.body);
    for (const auto& child : statement.body) {
        const zplus::ast::Statement* declaration = child.get();
        while (const auto* exported =
                   declaration
                       ? as<zplus::ast::ExportDeclaration>(declaration)
                       : nullptr) {
            declaration = exported->declaration.get();
        }
        const auto* function =
            declaration
                ? as<zplus::ast::FunctionDeclaration>(declaration)
                : nullptr;
        if (!function || function->namespaceName.empty()) continue;
        const Symbol* existing = findSymbol(function->internalName);
        if (!existing) continue;
        Symbol alias = *existing;
        alias.name = function->name;
        if (!declareSymbol(alias)) {
            error(*function, "duplicate declaration '" + function->name +
                                 "' in namespace '" + statement.name + "'");
        }
    }

    analyzeBlock(
        statement.body
    );

    exitScope();
}


void Analyzer::analyzeImport(
    const zplus::ast::ImportDeclaration&
) {
    // Module loading resolves imports before semantic analysis.
}

void Analyzer::analyzeUse(
    const zplus::ast::UseDeclaration& statement
) {
    error(statement, "'use' is only valid at module scope");
}


void Analyzer::analyzeExport(
    const zplus::ast::ExportDeclaration& statement
) {

    if (statement.declaration) {

        analyzeStatement(
            *statement.declaration
        );
    }
}


Type Analyzer::expressionType(
    const zplus::ast::Expression& expression
) {
    Type result;
    if (
        const auto* node =
            as<zplus::ast::Literal>(
                &expression
            )
    ) {
        result = typeOfLiteral(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::Identifier>(
                &expression
            )
    ) {
        result = typeOfIdentifier(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::UnaryExpression>(
                &expression
            )
    ) {
        result = typeOfUnary(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::BinaryExpression>(
                &expression
            )
    ) {
        result = typeOfBinary(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::AssignmentExpression>(
                &expression
            )
    ) {
        result = typeOfAssignment(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::ConditionalExpression>(
                &expression
            )
    ) {
        result = typeOfConditional(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::LambdaExpression>(
                &expression
            )
    ) {
        result = typeOfLambda(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::CallExpression>(
                &expression
            )
    ) {
        result = typeOfCall(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::MemberExpression>(
                &expression
            )
    ) {
        result = typeOfMember(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::IndexExpression>(
                &expression
            )
    ) {
        result = typeOfIndex(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::ArrayExpression>(
                &expression
            )
    ) {
        result = typeOfArray(
            *node
        );
    } else if (
        const auto* node =
            as<zplus::ast::TupleExpression>(
                &expression
            )
    ) {
        result = typeOfTuple(*node);
    } else {
        error(expression, "unsupported expression");
        result = Type::unknown();
    }
    expression.resolvedType = result;
    LanguageExpression info;
    info.sourceFile = expression.location.sourceFile;
    info.kind = zplus::ast::nodeKindName(expression.kind);
    info.type = typeName(result);
    info.line = expression.location.line;
    info.column = expression.location.column;
    info.endLine = expression.location.endLine;
    info.endColumn = expression.location.endColumn;
    if (const auto* identifier = as<zplus::ast::Identifier>(&expression)) {
        info.symbolId = identifier->bindingName;
    } else if (const auto* member =
                   as<zplus::ast::MemberExpression>(&expression)) {
        info.symbolId = member->languageSymbolId;
        if (!member->languageSymbolId.empty()) {
            languageReferences_.push_back({
                member->languageSymbolId, member->member,
                member->memberLocation.sourceFile,
                member->memberLocation.line,
                member->memberLocation.column, "member"
            });
        }
    }
    const auto existingExpression = std::find_if(
        languageExpressions_.begin(), languageExpressions_.end(),
        [&info](const LanguageExpression& item) {
            return item.sourceFile == info.sourceFile && item.line == info.line &&
                item.column == info.column && item.endLine == info.endLine &&
                item.endColumn == info.endColumn && item.kind == info.kind;
        });
    if (existingExpression == languageExpressions_.end()) {
        languageExpressions_.push_back(std::move(info));
    } else {
        *existingExpression = std::move(info);
    }
    return result;
}


Type Analyzer::typeOfLiteral(
    const zplus::ast::Literal& expression
) {

    switch (expression.kind) {

        case zplus::ast::Literal::Kind::Number:
            if (expectedExpressionType_ &&
                isIntegerType(expectedExpressionType_->kind)) {
                std::uint64_t magnitude = 0;
                const std::string& text = expression.value;
                int base = 10;
                const char* begin = text.data();
                if (text.size() > 2 && text[0] == '0' &&
                    (text[1] == 'x' || text[1] == 'X' ||
                     text[1] == 'b' || text[1] == 'B')) {
                    base = (text[1] == 'b' || text[1] == 'B') ? 2 : 16;
                    begin += 2;
                }
                const auto parsed = std::from_chars(
                    begin, text.data() + text.size(), magnitude, base);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != text.data() + text.size()) {
                    error(expression,
                          parsed.ec == std::errc::result_out_of_range
                              ? "integer literal is outside the supported 64-bit range"
                              : "non-integer numeric literal cannot be implicitly "
                                "converted to an integer type; use an explicit conversion",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                const TypeKind kind = expectedExpressionType_->kind;
                const unsigned width = integerWidthBits(kind);
                const bool signedType = isSignedIntegerType(kind);
                const std::uint64_t maximum =
                    signedType
                        ? (std::uint64_t{1} << (width - 1)) - 1
                        : (width == 64
                               ? std::numeric_limits<std::uint64_t>::max()
                               : (std::uint64_t{1} << width) - 1);
                if (magnitude > maximum) {
                    error(expression,
                          "integer literal is outside the range of '" +
                              typeName(*expectedExpressionType_) + "'",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                return *expectedExpressionType_;
            }
            return Type::number();

        case zplus::ast::Literal::Kind::String:
            if (currentInterruptFunction_) {
                error(expression,
                      "interrupt handlers cannot use managed strings",
                      zplus::DiagnosticCategory::Semantic);
                return Type::unknown();
            }
            return Type::string();

        case zplus::ast::Literal::Kind::Character:
            return Type::character();

        case zplus::ast::Literal::Kind::Boolean:
            return Type::boolean();

        case zplus::ast::Literal::Kind::Null:
            return Type::null();
    }

    return Type::unknown();
}


Type Analyzer::typeOfIdentifier(
    const zplus::ast::Identifier& expression
) {

    const std::string sourceModule =
        moduleNameForFile(expression.location.sourceFile);
    const Symbol* symbol = findSymbol(expression.name);
    if (!symbol && !sourceModule.empty()) {
        symbol = findModuleSymbol(sourceModule, expression.name);
    }

    if (!symbol) {
        const Symbol* uniquePublic = nullptr;
        bool ambiguous = false;
        for (const auto& scope : scopes_) {
            for (const auto& [key, candidate] : scope) {
                if (candidate.moduleName.empty() ||
                    candidate.originalName != expression.name ||
                    !candidate.isPublic || key != candidate.name) {
                    continue;
                }
                if (uniquePublic && uniquePublic->moduleName != candidate.moduleName) {
                    ambiguous = true;
                    break;
                }
                uniquePublic = &candidate;
            }
            if (ambiguous) break;
        }
        if (ambiguous) {
            error(expression, "ambiguous unqualified name '" + expression.name +
                                 "'; qualify it with a module name");
            return Type::unknown();
        }
        symbol = uniquePublic;
    }

    if (!symbol) {
        for (const auto& scope : scopes_) {
            for (const auto& [key, candidate] : scope) {
                if (!candidate.moduleName.empty() &&
                    candidate.originalName == expression.name &&
                    !candidate.isPublic &&
                    candidate.moduleName != sourceModule) {
                    error(expression, "declaration '" + expression.name +
                                          "' is private to module '" +
                                          candidate.moduleName + "'");
                    return Type::unknown();
                }
            }
        }
        error(
            expression,
            "undefined identifier '" +
            expression.name +
            "'"
        );

        return Type::unknown();
    }

    if (!symbol->moduleName.empty() && !symbol->isPublic &&
        symbol->moduleName != sourceModule) {
        error(expression, "declaration '" + expression.name +
                              "' is private to module '" + symbol->moduleName + "'");
        return Type::unknown();
    }
    if (!symbol->isFunction && !isDefinitelyAssigned(*symbol)) {
        error(expression, "variable '" + expression.name +
                              "' is used before it has been initialized",
              zplus::DiagnosticCategory::Type);
    }
    expression.bindingName = symbol->bindingName.empty()
        ? symbol->name
        : symbol->bindingName;
    languageReferences_.push_back({
        expression.bindingName,
        expression.name,
        expression.location.sourceFile,
        expression.location.line,
        expression.location.column
    });
    return symbol->type;
}


Type Analyzer::typeOfUnary(
    const zplus::ast::UnaryExpression& expression
) {

    if (!expression.operand) {

        error(
            expression,
            "missing operand for unary operator"
        );

        return Type::unknown();
    }

    if (expression.operatorType == zplus::TokenType::Minus &&
        expectedExpressionType_ &&
        isSignedIntegerType(expectedExpressionType_->kind)) {
        if (const auto* literal =
                as<zplus::ast::Literal>(expression.operand.get());
            literal &&
            literal->kind == zplus::ast::Literal::Kind::Number) {
            std::string_view digits = literal->value;
            int base = 10;
            if (digits.size() > 2 && digits[0] == '0' &&
                (digits[1] == 'x' || digits[1] == 'X' ||
                 digits[1] == 'b' || digits[1] == 'B')) {
                base = (digits[1] == 'b' || digits[1] == 'B') ? 2 : 16;
                digits.remove_prefix(2);
            }
            std::uint64_t magnitude = 0;
            const auto parsed = std::from_chars(
                digits.data(), digits.data() + digits.size(), magnitude, base);
            const unsigned width =
                integerWidthBits(expectedExpressionType_->kind);
            if (parsed.ec == std::errc{} &&
                parsed.ptr == digits.data() + digits.size() &&
                magnitude == (std::uint64_t{1} << (width - 1))) {
                return *expectedExpressionType_;
            }
        }
    }

    Type operand =
        expressionType(
            *expression.operand
        );
    if (isUnknown(operand)) {
        error(expression,
              "unary operator operand has unresolved type 'unknown'",
              zplus::DiagnosticCategory::Type);
        return Type::unknown();
    }

    switch (expression.operatorType) {

        case zplus::TokenType::Plus:
        case zplus::TokenType::Minus:
            if (
                !isNumeric(operand) &&
                !isUnknown(operand)
            ) {

                error(
                    expression,
                    "unary numeric operator requires a number"
                );

                return Type::unknown();
            }

            if (expression.operatorType == zplus::TokenType::Minus &&
                isIntegerType(operand.kind) &&
                !isSignedIntegerType(operand.kind)) {
                error(expression, "unary negation is not defined for unsigned integers",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }

            return operand.kind == TypeKind::TypeParameter ||
                    isIntegerType(operand.kind)
                ? operand
                : Type::number();

        case zplus::TokenType::Exclamation:
        case zplus::TokenType::Not:

            if (
                !isBoolean(operand) &&
                !isUnknown(operand)
            ) {

                error(
                    expression,
                    "logical NOT requires a boolean"
                );

                return Type::unknown();
            }

            return Type::boolean();

        case zplus::TokenType::BitNot:

            if (
                !isNumeric(operand) &&
                !isUnknown(operand)
            ) {

                error(
                    expression,
                    "bitwise NOT requires a number"
                );

                return Type::unknown();
            }

            return operand.kind == TypeKind::TypeParameter ||
                    isIntegerType(operand.kind)
                ? operand
                : Type::number();

        case zplus::TokenType::PlusPlus:
        case zplus::TokenType::MinusMinus:

            if (!expression.operand ||
                !isValidAssignmentTarget(*expression.operand)) {
                error(expression,
                      "increment/decrement requires a mutable variable, field, "
                      "or array element",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }

            if (const auto* identifier =
                    as<zplus::ast::Identifier>(expression.operand.get())) {
                if (const Symbol* symbol = findSymbol(identifier->name)) {
                    if (symbol->isConst) {
                        error(*identifier,
                              "cannot increment or decrement constant '" +
                                  identifier->name + "'",
                              zplus::DiagnosticCategory::Type);
                    } else if (!isDefinitelyAssigned(*symbol)) {
                        error(*identifier,
                              "variable '" + identifier->name +
                                  "' is used before it has been initialized",
                              zplus::DiagnosticCategory::Type);
                    }
                }
            }

            if (
                !isNumeric(operand) &&
                !isUnknown(operand)
            ) {

                error(
                    expression,
                    "increment/decrement requires a number"
                );

                return Type::unknown();
            }

            return operand;

        case zplus::TokenType::BitAnd:
            if (unsafeDepth_ == 0) {
                error(expression,
                      "raw address-of operation requires an 'unsafe' block",
                      zplus::DiagnosticCategory::Semantic);
                return Type::unknown();
            }
            if (!expression.operand) {
                error(expression, "address-of requires an operand");
                return Type::unknown();
            }
            if (!isValidAssignmentTarget(*expression.operand)) {
                error(expression, "address-of requires an addressable l-value",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            return Type::pointer(expressionType(*expression.operand));

        case zplus::TokenType::Star:
            if (unsafeDepth_ == 0) {
                error(expression,
                      "raw pointer dereference requires an 'unsafe' block",
                      zplus::DiagnosticCategory::Semantic);
                return Type::unknown();
            }
            if (!expression.operand) {
                error(expression, "pointer dereference requires an operand");
                return Type::unknown();
            }
            {
                const Type operandType = expressionType(*expression.operand);
                if (operandType.kind != TypeKind::Pointer) {
                    error(expression, "dereference operand must be a raw pointer",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                if (!operandType.elementType) {
                    error(expression, "pointer element type is missing",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                return *operandType.elementType;
            }

        default:

            error(
                expression,
                "unsupported unary operator"
            );

            return Type::unknown();
    }
}


std::optional<std::size_t> Analyzer::nativeSizeOf(const Type& type) {
    zplus::ir::Module module;
    std::unordered_set<const zplus::ast::StructDeclaration*> added;
    for (const auto& [key, declaration] : structDeclarations_) {
        (void)key;
        if (!declaration || !added.insert(declaration).second) continue;
        zplus::ir::StructType structure;
        structure.name = declaration->moduleName.empty()
            ? declaration->name
            : declaration->moduleName + "::" + declaration->name;
        structure.packed = declaration->packed;
        structure.nativeLayout = declaration->nativeLayout;
        structure.explicitAlignment = declaration->explicitAlignment;
        structure.isExtern = declaration->isExtern;
        structure.externalName = declaration->externalName;
        if (declaration->resolvedType) {
            for (const Type& argument : declaration->resolvedType->arguments) {
                if (argument.kind == TypeKind::TypeParameter) {
                    structure.genericParameters.push_back({
                        argument.name, argument.displayName, argument.constraints});
                }
            }
        }
        for (const auto& field : declaration->fields) {
            if (!field) continue;
            zplus::ir::StructField value;
            value.name = field->name;
            value.type = field->resolvedType.value_or(
                field->type ? resolveType(*field->type) : Type::unknown());
            value.explicitAlignment = field->explicitAlignment;
            structure.fields.push_back(std::move(value));
        }
        module.structTypes.push_back(std::move(structure));
    }
    for (const auto& [name, declaration] : classDeclarations_) {
        if (declaration) module.types.push_back("class:" + name);
    }
    try {
        return zplus::ir::MemoryLayoutCalculator(module).sizeOf(type);
    } catch (...) {
        return std::nullopt;
    }
}

Type Analyzer::typeOfBinary(
    const zplus::ast::BinaryExpression& expression
) {

    if (
        !expression.left ||
        !expression.right
    ) {

        error(
            expression,
            "invalid binary expression"
        );

        return Type::unknown();
    }

    if (expression.operatorType == zplus::TokenType::Is) {
        const Type left = expressionType(*expression.left);
        const auto* typeName =
            as<zplus::ast::Identifier>(expression.right.get());
        if (!typeName) {
            error(*expression.right,
                  "the right operand of 'is' must be a declared type name");
            return Type::boolean();
        }
        const std::string sourceModule =
            moduleNameForFile(expression.location.sourceFile);
        const std::string qualifiedName = sourceModule.empty()
            ? typeName->name
            : sourceModule + "::" + typeName->name;
        if (!userTypes_.contains(qualifiedName) &&
            !userTypes_.contains(typeName->name)) {
            error(*typeName, "unknown type '" + typeName->name + "'");
        }
        if (left.kind != TypeKind::Custom && left.kind != TypeKind::Unknown) {
            return Type::boolean();
        }
        return Type::boolean();
    }

    Type left =
        expressionType(
            *expression.left
        );

    const std::optional<Type> previousExpectedType = expectedExpressionType_;
    if (left.kind == TypeKind::Pointer &&
        (expression.operatorType == zplus::TokenType::Plus ||
         expression.operatorType == zplus::TokenType::Minus)) {
        expectedExpressionType_ = Type::isize();
    }
    Type right =
        expressionType(
            *expression.right
        );
    expectedExpressionType_ = previousExpectedType;

    if (isUnknown(left) || isUnknown(right)) {
        error(expression,
              "operator operands have unresolved type 'unknown'",
              zplus::DiagnosticCategory::Type);
        return Type::unknown();
    }

    switch (expression.operatorType) {


        case zplus::TokenType::Plus:
            if (left.kind == TypeKind::Pointer && isIntegerType(right.kind)) {
                if (unsafeDepth_ == 0) {
                    error(expression,
                          "pointer arithmetic requires an 'unsafe' block",
                          zplus::DiagnosticCategory::Semantic);
                    return Type::unknown();
                }
                if (!left.elementType || !nativeSizeOf(*left.elementType) ||
                    *nativeSizeOf(*left.elementType) == 0) {
                    error(expression,
                          "pointer arithmetic requires a sized primitive pointee",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                return left;
            }
            if (right.kind == TypeKind::Pointer && isIntegerType(left.kind)) {
                if (unsafeDepth_ == 0) {
                    error(expression,
                          "pointer arithmetic requires an 'unsafe' block",
                          zplus::DiagnosticCategory::Semantic);
                    return Type::unknown();
                }
                if (!right.elementType || !nativeSizeOf(*right.elementType) ||
                    *nativeSizeOf(*right.elementType) == 0) {
                    error(expression,
                          "pointer arithmetic requires a sized primitive pointee",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                return right;
            }
            if (
                left.kind == TypeKind::String &&
                right.kind == TypeKind::String
            ) {
                if (currentInterruptFunction_) {
                    error(expression,
                          "interrupt handlers cannot allocate managed strings",
                          zplus::DiagnosticCategory::Semantic);
                    return Type::unknown();
                }
                return Type::string();
            }

            if (isUnknown(left) || isUnknown(right)) {
                return Type::unknown();
            }

            [[fallthrough]];

        case zplus::TokenType::Minus:
            if (left.kind == TypeKind::Pointer &&
                isIntegerType(right.kind)) {
                if (unsafeDepth_ == 0) {
                    error(expression,
                          "pointer arithmetic requires an 'unsafe' block",
                          zplus::DiagnosticCategory::Semantic);
                    return Type::unknown();
                }
                if (!left.elementType || !nativeSizeOf(*left.elementType) ||
                    *nativeSizeOf(*left.elementType) == 0) {
                    error(expression,
                          "pointer arithmetic requires a sized primitive pointee",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                return left;
            }
            if (left.kind == TypeKind::Pointer &&
                right.kind == TypeKind::Pointer) {
                if (unsafeDepth_ == 0) {
                    error(expression,
                          "pointer subtraction requires an 'unsafe' block",
                          zplus::DiagnosticCategory::Semantic);
                }
                if (!left.elementType || !right.elementType ||
                    !typesEqual(*left.elementType, *right.elementType) ||
                    !nativeSizeOf(*left.elementType) ||
                    *nativeSizeOf(*left.elementType) == 0) {
                    error(expression,
                          "pointer subtraction requires matching sized pointee types",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                return Type::isize();
            }
            [[fallthrough]];
        case zplus::TokenType::Star:
        case zplus::TokenType::Slash:
        case zplus::TokenType::Percent:

            if (isUnknown(left) || isUnknown(right)) {
                return Type::unknown();
            }

            if (
                (
                    !isNumeric(left) &&
                    !isUnknown(left)
                ) ||
                (
                    !isNumeric(right) &&
                    !isUnknown(right)
                )
            ) {

                error(
                    expression,
                    "arithmetic operator requires numbers"
                );

                return Type::unknown();
            }

            if (left.kind == TypeKind::TypeParameter &&
                typesEqual(left, right)) {
                return left;
            }
            if (isIntegerType(left.kind) && isIntegerType(right.kind)) {
                Type promoted = commonIntegerType(left, right);
                if (isUnknown(promoted)) {
                    error(expression,
                          "mixed signed and unsigned arithmetic requires an "
                          "explicit conversion",
                          zplus::DiagnosticCategory::Type);
                }
                return promoted;
            }
            return Type::number();


        case zplus::TokenType::Less:
        case zplus::TokenType::LessEqual:
        case zplus::TokenType::Greater:
        case zplus::TokenType::GreaterEqual:

            if (
                (
                    !isNumeric(left) &&
                    !isUnknown(left)
                ) ||
                (
                    !isNumeric(right) &&
                    !isUnknown(right)
                )
            ) {

                error(
                    expression,
                    "comparison requires numbers"
                );
            }
            if (isIntegerType(left.kind) && isIntegerType(right.kind) &&
                isUnknown(commonIntegerType(left, right))) {
                error(expression,
                      "mixed signed and unsigned comparison requires an "
                      "explicit conversion",
                      zplus::DiagnosticCategory::Type);
            }

            return Type::boolean();


        case zplus::TokenType::EqualEqual:
        case zplus::TokenType::NotEqual:

            if ((left.kind == TypeKind::Optional &&
                 right.kind == TypeKind::Null) ||
                (right.kind == TypeKind::Optional &&
                 left.kind == TypeKind::Null) ||
                (left.kind == TypeKind::Pointer &&
                 right.kind == TypeKind::Null) ||
                (right.kind == TypeKind::Pointer &&
                 left.kind == TypeKind::Null) ||
                (left.kind == TypeKind::Function &&
                 right.kind == TypeKind::Null) ||
                (right.kind == TypeKind::Function &&
                 left.kind == TypeKind::Null) ||
                (left.kind == TypeKind::Function &&
                 right.kind == TypeKind::Function &&
                 typesEqual(left, right))) {
                return Type::boolean();
            }

            if (isNumeric(left) && isNumeric(right)) {
                if (isIntegerType(left.kind) && isIntegerType(right.kind) &&
                    isUnknown(commonIntegerType(left, right))) {
                    error(expression,
                          "mixed signed and unsigned comparison requires an "
                          "explicit conversion",
                          zplus::DiagnosticCategory::Type);
                }
                return Type::boolean();
            }

            if (
                !typesEqual(
                    left,
                    right
                )
            ) {

                error(
                    expression,
                    "cannot compare '" +
                    typeName(left) +
                    "' with '" +
                    typeName(right) +
                    "'"
                );
            }

            return Type::boolean();


        case zplus::TokenType::And:
        case zplus::TokenType::AndAnd:
        case zplus::TokenType::Or:
        case zplus::TokenType::OrOr:

            if (
                (
                    !isBoolean(left) &&
                    !isUnknown(left)
                ) ||
                (
                    !isBoolean(right) &&
                    !isUnknown(right)
                )
            ) {

                error(
                    expression,
                    "logical operators require booleans"
                );
            }

            return Type::boolean();


        case zplus::TokenType::BitAnd:
        case zplus::TokenType::BitOr:
        case zplus::TokenType::BitXor:
        case zplus::TokenType::LeftShift:
        case zplus::TokenType::RightShift:
        {

            if (
                (
                    !isNumeric(left) &&
                    !isUnknown(left)
                ) ||
                (
                    !isNumeric(right) &&
                    !isUnknown(right)
                )
            ) {

                error(
                    expression,
                    "bitwise operators require numbers"
                );
            }

            const bool shift =
                expression.operatorType == zplus::TokenType::LeftShift ||
                expression.operatorType == zplus::TokenType::RightShift;
            if (isIntegerType(left.kind) &&
                (!isIntegerType(right.kind) ||
                 (!shift && isUnknown(commonIntegerType(left, right))))) {
                error(expression,
                      "fixed-width bitwise operations require compatible integer "
                      "types; convert operands explicitly",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }

            if (shift && isIntegerType(left.kind) &&
                isIntegerType(right.kind)) {
                return left;
            }
            if (isIntegerType(left.kind) && isIntegerType(right.kind)) {
                Type promoted = commonIntegerType(left, right);
                if (isUnknown(promoted)) {
                    error(expression,
                          "mixed signed and unsigned bitwise operations require "
                          "an explicit conversion",
                          zplus::DiagnosticCategory::Type);
                }
                return promoted;
            }
            return Type::number();
        }


        default:

            error(
                expression,
                "unsupported binary operator"
            );

            return Type::unknown();
    }
}


Type Analyzer::typeOfAssignment(
    const zplus::ast::AssignmentExpression& expression
) {

    if (
        !expression.target ||
        !expression.value
    ) {

        error(
            expression,
            "invalid assignment expression"
        );

        return Type::unknown();
    }

    Type target =
        targetType(
            *expression.target
        );

    if (expression.operatorType != zplus::TokenType::Equal) {
        const auto* identifier =
            as<zplus::ast::Identifier>(expression.target.get());
        if (identifier) {
            if (const Symbol* symbol = findSymbol(identifier->name);
                symbol && !isDefinitelyAssigned(*symbol)) {
                error(*identifier,
                      "variable '" + identifier->name +
                          "' is used before it has been initialized",
                      zplus::DiagnosticCategory::Type);
            }
        }
    }

    const auto* arrayValue =
        as<zplus::ast::ArrayExpression>(expression.value.get());
    const std::optional<Type> previousExpectedType = expectedExpressionType_;
    if ((arrayValue && arrayValue->elements.empty() &&
         target.kind == TypeKind::Array) ||
        target.kind == TypeKind::Int ||
        (target.kind >= TypeKind::I8 && target.kind <= TypeKind::USize)) {
        expectedExpressionType_ = target;
    }
    Type value =
        expressionType(
            *expression.value
        );
    expectedExpressionType_ = previousExpectedType;

    if (expression.operatorType != zplus::TokenType::Equal &&
        isIntegerType(target.kind)) {
        const Type promoted = commonIntegerType(target, value);
        if (isUnknown(promoted) ||
            integerWidthBits(value.kind) > integerWidthBits(target.kind)) {
            error(expression,
                  "compound assignment would narrow or mix signedness; convert "
                  "the value explicitly",
                  zplus::DiagnosticCategory::Type);
        }
    }

    if (!isValidAssignmentTarget(
            *expression.target
        )) {

        error(
            expression,
            "invalid assignment target"
        );

        return Type::unknown();
    }


    if (
        expression.operatorType !=
        zplus::TokenType::Equal
    ) {

        switch (
            expression.operatorType
        ) {

            case zplus::TokenType::PlusEqual:

                if (
                    !(
                        isNumeric(target) &&
                        isNumeric(value)
                    ) &&
                    !(
                        target.kind ==
                            TypeKind::String &&
                        value.kind ==
                            TypeKind::String
                    )
                ) {

                    error(
                        expression,
                        "'+=' requires compatible values",
                        zplus::DiagnosticCategory::Type
                    );
                }

                break;

            case zplus::TokenType::MinusEqual:
            case zplus::TokenType::StarEqual:
            case zplus::TokenType::SlashEqual:
            case zplus::TokenType::PercentEqual:
            case zplus::TokenType::AndEqual:
            case zplus::TokenType::OrEqual:
            case zplus::TokenType::XorEqual:
            case zplus::TokenType::LeftShiftEqual:
            case zplus::TokenType::RightShiftEqual:

                if (
                    !isNumeric(target) ||
                    !isNumeric(value)
                ) {

                    error(
                        expression,
                        "compound assignment requires numbers",
                        zplus::DiagnosticCategory::Type
                    );
                }

                break;

            default:
                break;
        }
    }

    if (
        !isAssignable(
            target,
            value
        )
    ) {

        error(
            expression,
            "cannot assign '" +
            typeName(value) +
            "' to '" +
            typeName(target) +
            "'",
            zplus::DiagnosticCategory::Type
        );

        return Type::unknown();
    }

    if (
        const auto* identifier =
            as<
                zplus::ast::Identifier
            >(expression.target.get())
    ) {

        Symbol* symbol =
            findSymbol(
                identifier->name
            );

        if (!symbol) {

            error(
                *identifier,
                "undefined variable '" +
                identifier->name +
                "'"
            );

            return Type::unknown();
        }

        if (symbol->isConst) {

            error(
                *identifier,
                "cannot assign to constant '" +
                identifier->name +
                "'"
            );

            return Type::unknown();
        }

        symbol->initialized = true;
        markDefinitelyAssigned(*symbol);
    }

    return target;
}


Type Analyzer::typeOfConditional(
    const zplus::ast::ConditionalExpression& expression
) {

    if (
        !expression.condition ||
        !expression.thenExpression ||
        !expression.elseExpression
    ) {

        error(
            expression,
            "invalid conditional expression"
        );

        return Type::unknown();
    }

    Type condition =
        expressionType(
            *expression.condition
        );

    if (
        !isBoolean(condition) &&
        !isUnknown(condition)
    ) {

        error(
            *expression.condition,
            "conditional expression requires a boolean condition"
        );
    }

    Type thenType =
        expressionType(
            *expression.thenExpression
        );

    Type elseType =
        expressionType(
            *expression.elseExpression
        );

    if (isUnknown(thenType) || isUnknown(elseType)) {
        return Type::unknown();
    }

    if (!typesEqual(
            thenType,
            elseType
        )) {

        error(
            expression,
            "conditional branches must have compatible types"
        );

        return Type::unknown();
    }

    return thenType;
}

Type Analyzer::typeOfLambda(
    const zplus::ast::LambdaExpression& expression
) {
    const Type previousReturnType = currentReturnType_;
    const std::string previousFunction = currentFunctionName_;

    std::vector<Type> parameterTypes;
    parameterTypes.reserve(expression.parameters.size());
    std::unordered_set<std::string> parameterNames;
    for (const auto& parameter : expression.parameters) {
        if (!parameter) {
            parameterTypes.push_back(Type::unknown());
            continue;
        }
        if (parameter->bindingName.empty()) {
            const_cast<zplus::ast::Parameter*>(parameter.get())->bindingName =
                createBindingName();
        }
        parameterNames.insert(parameter->name);
        parameterTypes.push_back(parameter->type
            ? resolveType(*parameter->type)
            : Type::unknown());
        parameter->resolvedType = parameterTypes.back();
    }

    const Type returnType = expression.returnType
        ? resolveType(*expression.returnType)
        : Type::voidType();
    if (expression.returnType) {
        expression.returnType->resolvedType = returnType;
    }

    const_cast<zplus::ast::LambdaExpression&>(expression).captures.clear();
    const_cast<zplus::ast::LambdaExpression&>(expression).captureNames.clear();
    const_cast<zplus::ast::LambdaExpression&>(expression).captureBindings.clear();
    const_cast<zplus::ast::LambdaExpression&>(expression).captureTypes.clear();
    std::unordered_set<std::string> seenCaptures;
    std::function<void(const zplus::ast::Node&)> scanNode =
        [&](const zplus::ast::Node& node) {
            if (const auto* identifier =
                    dynamic_cast<const zplus::ast::Identifier*>(&node)) {
                if (parameterNames.contains(identifier->name) ||
                    seenCaptures.contains(identifier->name)) {
                    return;
                }
                if (const Symbol* symbol = findSymbol(identifier->name);
                    symbol && !symbol->isFunction &&
                    !symbol->bindingName.empty()) {
                    const_cast<zplus::ast::LambdaExpression&>(expression).captures.push_back(symbol->bindingName);
                    const_cast<zplus::ast::LambdaExpression&>(expression).captureNames.push_back(identifier->name);
                    const_cast<zplus::ast::LambdaExpression&>(expression).captureBindings.push_back(createBindingName());
                    const_cast<zplus::ast::LambdaExpression&>(expression).captureTypes.push_back(symbol->type);
                    seenCaptures.insert(identifier->name);
                }
                return;
            }
            if (const auto* unary =
                    dynamic_cast<const zplus::ast::UnaryExpression*>(&node)) {
                if (unary->operand) scanNode(*unary->operand);
            } else if (const auto* binary =
                           dynamic_cast<const zplus::ast::BinaryExpression*>(&node)) {
                if (binary->left) scanNode(*binary->left);
                if (binary->right) scanNode(*binary->right);
            } else if (const auto* assignment =
                           dynamic_cast<const zplus::ast::AssignmentExpression*>(&node)) {
                if (assignment->target) scanNode(*assignment->target);
                if (assignment->value) scanNode(*assignment->value);
            } else if (const auto* conditional =
                           dynamic_cast<const zplus::ast::ConditionalExpression*>(&node)) {
                if (conditional->condition) scanNode(*conditional->condition);
                if (conditional->thenExpression) scanNode(*conditional->thenExpression);
                if (conditional->elseExpression) scanNode(*conditional->elseExpression);
            } else if (const auto* call =
                           dynamic_cast<const zplus::ast::CallExpression*>(&node)) {
                if (call->callee) scanNode(*call->callee);
                for (const auto& argument : call->arguments) {
                    if (argument) scanNode(*argument);
                }
            } else if (const auto* member =
                           dynamic_cast<const zplus::ast::MemberExpression*>(&node)) {
                if (member->object) scanNode(*member->object);
            } else if (const auto* index =
                           dynamic_cast<const zplus::ast::IndexExpression*>(&node)) {
                if (index->object) scanNode(*index->object);
                if (index->index) scanNode(*index->index);
            } else if (const auto* array =
                           dynamic_cast<const zplus::ast::ArrayExpression*>(&node)) {
                for (const auto& element : array->elements) {
                    if (element) scanNode(*element);
                }
            } else if (const auto* tuple =
                           dynamic_cast<const zplus::ast::TupleExpression*>(&node)) {
                for (const auto& element : tuple->elements) {
                    if (element) scanNode(*element);
                }
            } else if (const auto* statement =
                           dynamic_cast<const zplus::ast::ExpressionStatement*>(&node)) {
                if (statement->expression) scanNode(*statement->expression);
            } else if (const auto* variable =
                           dynamic_cast<const zplus::ast::VariableDeclaration*>(&node)) {
                if (variable->initializer) scanNode(*variable->initializer);
            } else if (const auto* assignment =
                           dynamic_cast<const zplus::ast::AssignmentStatement*>(&node)) {
                if (assignment->target) scanNode(*assignment->target);
                if (assignment->value) scanNode(*assignment->value);
            } else if (const auto* blockIf =
                           dynamic_cast<const zplus::ast::IfStatement*>(&node)) {
                if (blockIf->condition) scanNode(*blockIf->condition);
                for (const auto& statement : blockIf->thenBody) {
                    if (statement) scanNode(*statement);
                }
                for (const auto& statement : blockIf->elseBody) {
                    if (statement) scanNode(*statement);
                }
            } else if (const auto* blockReturn =
                           dynamic_cast<const zplus::ast::ReturnStatement*>(&node)) {
                if (blockReturn->value) scanNode(*blockReturn->value);
            }
        };

    for (const auto& statement : expression.body) {
        if (statement) scanNode(*statement);
    }

    enterScope(&expression.body, &expression.location);
    ++functionDepth_;
    currentReturnType_ = returnType;
    currentFunctionName_ = "<lambda>";

    for (std::size_t index = 0;
         index < expression.captureNames.size(); ++index) {
        const std::string& captureName = expression.captureNames[index];
        const Symbol* source = findSymbol(captureName);
        if (!source || index >= expression.captureBindings.size() ||
            index >= expression.captureTypes.size()) {
            continue;
        }
        Symbol capture;
        capture.name = captureName;
        capture.bindingName = expression.captureBindings[index];
        capture.originalName = captureName;
        capture.type = expression.captureTypes[index];
        capture.isConst = source->isConst;
        capture.initialized = true;
        definiteAssignment_[capture.bindingName] = true;
        declareSymbol(capture);
    }

    for (std::size_t index = 0; index < expression.parameters.size(); ++index) {
        const auto& parameter = expression.parameters[index];
        if (!parameter) continue;
        parameter->bindingName = createBindingName();
        Symbol symbol;
        symbol.name = parameter->name;
        symbol.bindingName = parameter->bindingName;
        symbol.originalName = parameter->name;
        symbol.type = parameterTypes[index];
        symbol.initialized = true;
        definiteAssignment_[symbol.bindingName] = true;
        declareSymbol(symbol);
    }
    analyzeBlock(expression.body);
    exitScope();
    --functionDepth_;
    currentReturnType_ = previousReturnType;
    currentFunctionName_ = previousFunction;

    Type lambdaType =
        Type::function(std::move(parameterTypes), returnType);
    lambdaType.isClosureFunction = true;
    return lambdaType;
}


Type Analyzer::typeOfCall(
    const zplus::ast::CallExpression& expression
) {
    const std::optional<Type> expectedReturnType = expectedExpressionType_;
    struct ExpectedTypeRestore {
        std::optional<Type>& slot;
        std::optional<Type> value;
        ~ExpectedTypeRestore() { slot = std::move(value); }
    } restoreExpectedType{expectedExpressionType_, expectedExpressionType_};
    expectedExpressionType_.reset();

    if (!expression.callee) {

        error(
            expression,
            "missing function in call"
        );

        return Type::unknown();
    }

    const auto* calleeIdentifier =
        as<zplus::ast::Identifier>(expression.callee.get());
    if (calleeIdentifier && calleeIdentifier->name == "ptrCast") {
        if (expression.explicitTypeArguments.size() != 1 ||
            expression.arguments.size() != 1 ||
            !expression.arguments.front()) {
            error(expression,
                  "ptrCast<T>(value) requires one pointer or integer type "
                  "argument and one value",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        if (unsafeDepth_ == 0) {
            error(expression,
                  "raw pointer casts require an 'unsafe' block",
                  zplus::DiagnosticCategory::Semantic);
            return Type::unknown();
        }
        const Type target =
            resolveType(*expression.explicitTypeArguments.front());
        const Type source = expressionType(*expression.arguments.front());
        if ((target.kind != TypeKind::Pointer &&
             !isIntegerType(target.kind)) ||
            (target.kind == TypeKind::Pointer && !target.elementType)) {
            error(*expression.explicitTypeArguments.front(),
                  "ptrCast target must be a pointer or integer type",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        if (source.kind != TypeKind::Pointer &&
            !isIntegerType(source.kind)) {
            error(*expression.arguments.front(),
                  "ptrCast source must be a pointer or integer address",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        return target;
    }

    if (calleeIdentifier &&
        (calleeIdentifier->name == "sizeof" ||
         calleeIdentifier->name == "alignof" ||
         calleeIdentifier->name == "offsetof")) {
        const bool offsetQuery = calleeIdentifier->name == "offsetof";
        const std::size_t expectedArguments = offsetQuery ? 1 : 0;
        if (expression.explicitTypeArguments.size() != 1 ||
            expression.arguments.size() != expectedArguments) {
            error(expression, calleeIdentifier->name +
                "<T>() requires one explicit type argument" +
                (offsetQuery ? " and one field-name string" : " and no value arguments"),
                zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        const Type queriedType = resolveType(*expression.explicitTypeArguments.front());
        expression.resolvedTypeArguments = {queriedType};
        std::string fieldName;
        if (offsetQuery) {
            const auto* literal = expression.arguments.front()
                ? as<zplus::ast::Literal>(expression.arguments.front().get())
                : nullptr;
            if (!literal || literal->kind != zplus::ast::Literal::Kind::String) {
                error(*expression.arguments.front(),
                      "offsetof<T> field name must be a string literal",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            fieldName = literal->value;
        }

        zplus::ir::Module layoutModule;
        std::unordered_set<const zplus::ast::StructDeclaration*> added;
        for (const auto& [key, declaration] : structDeclarations_) {
            (void)key;
            if (!declaration || !added.insert(declaration).second) continue;
            zplus::ir::StructType structure;
            structure.name = declaration->moduleName.empty()
                ? declaration->name
                : declaration->moduleName + "::" + declaration->name;
            structure.packed = declaration->packed;
            structure.nativeLayout = declaration->nativeLayout;
            structure.explicitAlignment = declaration->explicitAlignment;
            structure.isExtern = declaration->isExtern;
            structure.externalName = declaration->externalName;
            if (declaration->resolvedType) {
                for (const Type& argument : declaration->resolvedType->arguments) {
                    if (argument.kind == TypeKind::TypeParameter) {
                        structure.genericParameters.push_back({
                            argument.name, argument.displayName, argument.constraints});
                    }
                }
            }
            for (const auto& field : declaration->fields) {
                if (!field) continue;
                zplus::ir::StructField value;
                value.name = field->name;
                value.type = field->resolvedType.value_or(
                    field->type ? resolveType(*field->type) : Type::unknown());
                value.explicitAlignment = field->explicitAlignment;
                structure.fields.push_back(std::move(value));
            }
            layoutModule.structTypes.push_back(std::move(structure));
        }
        try {
            const zplus::ir::MemoryLayoutCalculator calculator(layoutModule);
            if (offsetQuery) (void)calculator.offsetOf(queriedType, fieldName);
            else if (calleeIdentifier->name == "sizeof") {
                (void)calculator.sizeOf(queriedType);
            } else {
                (void)calculator.alignOf(queriedType);
            }
        } catch (const std::exception& exception) {
            error(expression, exception.what(), zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        return Type::usize();
    }

    if (currentInterruptFunction_ && calleeIdentifier) {
        const std::string& name = calleeIdentifier->name;
        const bool interruptSafe = name == "__zp_halt" ||
            name == "__zp_cli" || name == "__zp_sti" ||
            name == "__zp_mfence" || name == "__zp_lfence" ||
            name == "__zp_sfence" || name == "__zp_rdtsc" ||
            name == "__zp_invlpg" || name.rfind("__zp_atomic_", 0) == 0 ||
            name.rfind("__zp_volatile_", 0) == 0 ||
            name.rfind("__zp_mem", 0) == 0 ||
            name.rfind("__zp_port_", 0) == 0 ||
            name == "__zp_ptr_to_usize" ||
            name == "__zp_ptr_from_usize";
        if (!interruptSafe) {
            error(expression,
                  "interrupt handlers cannot call hosted, managed, or ordinary Z+ functions",
                  zplus::DiagnosticCategory::Semantic);
            return Type::unknown();
        }
    }

    Type castType = Type::unknown();
    if (calleeIdentifier) {
        const std::string& name = calleeIdentifier->name;
        if (name == "number") castType = Type::number();
        else if (name == "int") castType = Type::intType();
        else if (name == "i8") castType = Type::i8();
        else if (name == "i16") castType = Type::i16();
        else if (name == "i32") castType = Type::i32();
        else if (name == "i64") castType = Type::i64();
        else if (name == "u8") castType = Type::u8();
        else if (name == "u16") castType = Type::u16();
        else if (name == "u32") castType = Type::u32();
        else if (name == "u64") castType = Type::u64();
        else if (name == "isize") castType = Type::isize();
        else if (name == "usize") castType = Type::usize();
    }
    if (calleeIdentifier && castType.kind != TypeKind::Unknown) {
        if (expression.arguments.size() != 1 || !expression.arguments[0]) {
            error(expression, calleeIdentifier->name +
                                  "(value) expects exactly one argument",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        const Type source = expressionType(*expression.arguments[0]);
        if (!isNumeric(source)) {
            error(expression, calleeIdentifier->name +
                                  "(value) requires a numeric argument",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        return castType;
    }
    const auto* qualifiedRecordMember =
        as<zplus::ast::MemberExpression>(expression.callee.get());
    const auto* moduleQualifier = qualifiedRecordMember
        ? as<zplus::ast::Identifier>(qualifiedRecordMember->object.get())
        : nullptr;
    const bool qualifiedRecordCall =
        qualifiedRecordMember && moduleQualifier;
    if (calleeIdentifier || qualifiedRecordCall) {
        const std::string sourceModule =
            moduleNameForFile(expression.location.sourceFile);
        const std::string recordName = calleeIdentifier
            ? calleeIdentifier->name
            : qualifiedRecordMember->member;
        std::string structKey = qualifiedRecordCall
            ? moduleQualifier->name + "::" + recordName
            : recordName;
        if (calleeIdentifier && !sourceModule.empty()) {
            const std::string localKey =
                sourceModule + "::" + recordName;
            if (structDeclarations_.contains(localKey) ||
                classDeclarations_.contains(localKey)) {
                structKey = localKey;
            }
        }

        const auto instantiateRecord =
            [&](const Type& declarationType,
                const std::vector<Type>& fieldTypes,
                std::size_t requiredCount,
                const std::string& recordName) -> Type {
                if (expression.arguments.size() < requiredCount ||
                    expression.arguments.size() > fieldTypes.size()) {
                    error(expression, "constructor for '" + recordName +
                        "' expects " +
                        (requiredCount == fieldTypes.size()
                            ? std::to_string(fieldTypes.size())
                            : std::to_string(requiredCount) + " to " +
                                  std::to_string(fieldTypes.size())) +
                        " arguments");
                    return Type::unknown();
                }

                if (!expression.explicitTypeArguments.empty() &&
                    expression.explicitTypeArguments.size() !=
                        declarationType.arguments.size()) {
                    error(expression, "generic type '" + recordName +
                        "' requires exactly " +
                        std::to_string(declarationType.arguments.size()) +
                        " explicit type argument(s)",
                        zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }

                TypeSubstitution substitutions;
                std::vector<Type> typeArguments;
                typeArguments.reserve(declarationType.arguments.size());
                if (!expression.explicitTypeArguments.empty()) {
                    for (std::size_t index = 0;
                         index < expression.explicitTypeArguments.size();
                         ++index) {
                        Type actual = resolveType(
                            *expression.explicitTypeArguments[index]);
                        if (!unify(declarationType.arguments[index], actual,
                                   substitutions)) {
                            error(*expression.explicitTypeArguments[index],
                                  "invalid type argument '" + typeName(actual) +
                                      "' for '" + recordName + "'",
                                  zplus::DiagnosticCategory::Type);
                            return Type::unknown();
                        }
                        typeArguments.push_back(std::move(actual));
                    }
                }

                std::vector<Type> argumentTypes;
                argumentTypes.reserve(expression.arguments.size());
                for (std::size_t index = 0;
                     index < expression.arguments.size(); ++index) {
                    const auto& argument = expression.arguments[index];
                    if (!argument) {
                        argumentTypes.push_back(Type::unknown());
                        continue;
                    }
                    const Type expected =
                        substitute(fieldTypes[index], substitutions);
                    const auto* array =
                        as<zplus::ast::ArrayExpression>(argument.get());
                    const std::optional<Type> previousExpectedType =
                        expectedExpressionType_;
                    if (isIntegerType(expected.kind) ||
                        (expected.kind == TypeKind::Array &&
                         (array || expected.fixedArrayLength))) {
                        expectedExpressionType_ = expected;
                    }
                    argumentTypes.push_back(expressionType(*argument));
                    expectedExpressionType_ = previousExpectedType;
                }

                for (std::size_t index = 0; index < argumentTypes.size(); ++index) {
                    const Type expected = substitute(fieldTypes[index], substitutions);
                    const bool matched = expression.explicitTypeArguments.empty()
                        ? unify(fieldTypes[index], argumentTypes[index], substitutions)
                        : isAssignable(expected, argumentTypes[index]);
                    if (!matched) {
                        error(*expression.arguments[index],
                              "constructor argument for field " +
                                  std::to_string(index + 1) + " of '" + recordName +
                                  "' has type '" + typeName(argumentTypes[index]) +
                                  "', expected '" +
                                  typeName(substitute(fieldTypes[index], substitutions)) +
                                  "'",
                              zplus::DiagnosticCategory::Type);
                        return Type::unknown();
                    }
                }

                if (expression.explicitTypeArguments.empty()) {
                    for (const Type& parameter : declarationType.arguments) {
                        Type argument = substitute(parameter, substitutions);
                        if ((argument.kind == TypeKind::TypeParameter &&
                             argument.name == parameter.name) ||
                            argument.kind == TypeKind::Unknown) {
                            error(expression, "cannot infer type parameter '" +
                                typeName(parameter) + "' for '" + recordName + "'",
                                zplus::DiagnosticCategory::Type);
                            return Type::unknown();
                        }
                        typeArguments.push_back(std::move(argument));
                    }
                }
                expression.resolvedTypeArguments = typeArguments;
                return Type::custom(declarationType.name, std::move(typeArguments));
            };

        const auto structure = structDeclarations_.find(structKey);
        if (structure != structDeclarations_.end()) {
            const auto& declaration = *structure->second;
            if (!declaration.isPublic &&
                declaration.moduleName != sourceModule) {
                error(expression,
                      "struct '" + declaration.name + "' is private to module '" +
                          declaration.moduleName + "'",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            if (qualifiedRecordCall) {
                qualifiedRecordMember->resolvedName = structKey;
                qualifiedRecordMember->languageSymbolId = "type:" + structKey;
            }
            const auto type = userTypes_.find(structKey);
            const Type declarationType = type == userTypes_.end()
                ? Type::custom(structKey)
                : type->second;
            pushGenericTypeParameters(
                declaration.genericParameters, declarationType.name);
            std::vector<Type> fieldTypes;
            std::size_t requiredCount = declaration.fields.size();
            for (const auto& field : declaration.fields) {
                if (!field) {
                    fieldTypes.push_back(Type::unknown());
                    continue;
                }
                fieldTypes.push_back(
                    field->type
                        ? resolveType(*field->type)
                        : (field->defaultValue
                            ? expressionType(*field->defaultValue)
                            : Type::unknown()));
            }
            while (requiredCount > 0 &&
                   declaration.fields[requiredCount - 1] &&
                   declaration.fields[requiredCount - 1]->defaultValue) {
                --requiredCount;
            }
            Type result = instantiateRecord(
                declarationType, fieldTypes, requiredCount, declaration.name);
            popGenericTypeParameters();
            return result;
        }

        if (calleeIdentifier) {
            const auto privateType = privateTypeOwners_.find(recordName);
            if (privateType != privateTypeOwners_.end() &&
                privateType->second != sourceModule) {
                error(*calleeIdentifier,
                      "struct '" + recordName + "' is private to module '" +
                          privateType->second + "'",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
        }

        const auto klass = classDeclarations_.find(structKey);
        if (calleeIdentifier && klass != classDeclarations_.end()) {
            const auto& declaration = *klass->second;
            const std::string canonicalName = declaration.moduleName.empty()
                ? declaration.name
                : declaration.moduleName + "::" + declaration.name;
            const auto type = userTypes_.find(structKey);
            const Type declarationType = type == userTypes_.end()
                ? Type::custom(canonicalName)
                : type->second;
            pushGenericTypeParameters(
                declaration.genericParameters, declarationType.name);
            std::vector<Type> fieldTypes;
            std::size_t requiredCount = declaration.fields.size();
            for (const auto& field : declaration.fields) {
                if (!field) {
                    fieldTypes.push_back(Type::unknown());
                    continue;
                }
                fieldTypes.push_back(
                    field->type
                        ? resolveType(*field->type)
                        : (field->initializer
                            ? expressionType(*field->initializer)
                            : Type::unknown()));
            }
            while (requiredCount > 0 &&
                   declaration.fields[requiredCount - 1] &&
                   declaration.fields[requiredCount - 1]->initializer) {
                --requiredCount;
            }
            Type result = instantiateRecord(
                declarationType, fieldTypes, requiredCount, declaration.name);
            popGenericTypeParameters();
            return result;
        }
    }

    Type calleeType =
        expressionType(
            *expression.callee
        );

    if (calleeIdentifier &&
        calleeIdentifier->name.rfind("__zp_", 0) == 0 &&
        unsafeDepth_ == 0) {
        error(expression,
              "hardware, volatile, atomic, and memory intrinsics require an 'unsafe' block",
              zplus::DiagnosticCategory::Semantic);
        return Type::unknown();
    }

    if (calleeIdentifier && calleeIdentifier->name == "printm") {
        warning(
            *calleeIdentifier,
            "printm() is deprecated; use printz() instead"
        );
    }


    std::vector<Type> argumentTypes;

    const BuiltinMetadata* calledBuiltin = nullptr;
    if (calleeIdentifier) {
        calledBuiltin = builtinRegistry_.find(calleeIdentifier->name);
    }

    std::vector<Type> resolvedExplicitTypeArguments;
    TypeSubstitution argumentContextSubstitutions;
    if (calleeType.kind == TypeKind::Function &&
        !calleeType.genericParameters.empty() &&
        expression.explicitTypeArguments.size() ==
            calleeType.genericParameters.size()) {
        resolvedExplicitTypeArguments.reserve(
            expression.explicitTypeArguments.size());
        for (std::size_t index = 0;
             index < expression.explicitTypeArguments.size();
             ++index) {
            Type argument = expression.explicitTypeArguments[index]
                ? resolveType(*expression.explicitTypeArguments[index])
                : Type::unknown();
            argumentContextSubstitutions.emplace(
                calleeType.genericParameters[index].id, argument);
            resolvedExplicitTypeArguments.push_back(std::move(argument));
        }
    }

    for (std::size_t index = 0;
         index < expression.arguments.size();
         ++index) {
        const auto& argument = expression.arguments[index];
        if (!argument) {
            argumentTypes.push_back(Type::unknown());
            continue;
        }

        const Type* expectedType = nullptr;
        std::optional<Type> contextualExpectedType;
        if (calledBuiltin &&
            !calledBuiltin->signature.parameters.empty()) {
            const std::size_t parameter =
                std::min(index, calledBuiltin->signature.parameters.size() - 1);
            expectedType = &calledBuiltin->signature.parameters[parameter];
        } else if (calleeType.kind == TypeKind::Function &&
                   index < calleeType.parameters.size()) {
            contextualExpectedType =
                substitute(calleeType.parameters[index],
                           argumentContextSubstitutions);
            expectedType = &*contextualExpectedType;
        }

        const auto* array =
            as<zplus::ast::ArrayExpression>(argument.get());
        const std::optional<Type> previousExpectedType =
            expectedExpressionType_;
        if (expectedType && isIntegerType(expectedType->kind)) {
            expectedExpressionType_ = *expectedType;
        } else if (array && array->elements.empty() &&
                   expectedType && expectedType->kind == TypeKind::Array &&
                   !hasTypeParameter(*expectedType)) {
            expectedExpressionType_ = *expectedType;
        }
        argumentTypes.push_back(expressionType(*argument));
        expectedExpressionType_ = previousExpectedType;
    }

    if (calleeIdentifier && calleeIdentifier->name == "__zp_asm") {
        if (unsafeDepth_ == 0) {
            error(expression,
                  "__zp_asm is unsafe and must be used inside an unsafe block",
                  zplus::DiagnosticCategory::Semantic);
        }
        if (argumentTypes.size() < 1) {
            error(expression,
                  "__zp_asm requires an assembly template",
                  zplus::DiagnosticCategory::Type);
        } else {
            const auto* templateLiteral =
                as<zplus::ast::Literal>(expression.arguments[0].get());
            if (!templateLiteral ||
                templateLiteral->kind != zplus::ast::Literal::Kind::String ||
                templateLiteral->value.empty()) {
                error(expression,
                      "__zp_asm template must be a non-empty string literal",
                      zplus::DiagnosticCategory::Type);
            } else {
                static const std::unordered_set<std::string> supportedInstructions{
                    "nop", "mov", "lea", "add", "sub", "and", "or", "xor",
                    "inc", "dec", "not", "neg", "imul", "cmp", "test"
                };
                std::istringstream templateStream(templateLiteral->value);
                std::string instruction;
                templateStream >> instruction;
                std::transform(instruction.begin(), instruction.end(),
                               instruction.begin(), [](unsigned char c) {
                                   return static_cast<char>(std::tolower(c));
                               });
                if (!supportedInstructions.contains(instruction)) {
                    error(expression,
                          "unsupported inline assembly instruction '" +
                          instruction + "'",
                          zplus::DiagnosticCategory::Semantic);
                }
            }
        }

        std::size_t index = 1;
        while (index < expression.arguments.size()) {
            const auto* constraintLiteral =
                as<zplus::ast::Literal>(expression.arguments[index].get());
            if (!constraintLiteral ||
                constraintLiteral->kind != zplus::ast::Literal::Kind::String) {
                error(*expression.arguments[index],
                      "__zp_asm constraint must be a string literal",
                      zplus::DiagnosticCategory::Type);
                ++index;
                continue;
            }
            const std::string& constraint = constraintLiteral->value;
            if (constraint.rfind("clobber:", 0) == 0) {
                const std::string clobber = constraint.substr(8);
                if (clobber != "memory" && clobber != "rax" &&
                    clobber != "rcx" && clobber != "rdx" &&
                    clobber != "rbx" && clobber != "rbp" &&
                    clobber != "rsi" && clobber != "rdi" &&
                    clobber != "r8" && clobber != "r9" &&
                    clobber != "r10" && clobber != "r11" &&
                    clobber != "r12" && clobber != "r13" &&
                    clobber != "r14" && clobber != "r15") {
                    error(*expression.arguments[index],
                          "unsupported inline assembly clobber '" + clobber +
                          "'",
                          zplus::DiagnosticCategory::Semantic);
                }
                ++index;
                continue;
            }
            if (constraint != "=r" && constraint != "=m" &&
                constraint != "r" && constraint != "m" &&
                constraint != "i") {
                error(*expression.arguments[index],
                      "unsupported inline assembly constraint '" +
                      constraint + "'",
                      zplus::DiagnosticCategory::Semantic);
                ++index;
                continue;
            }
            if (index + 1 >= expression.arguments.size()) {
                error(*expression.arguments[index],
                      "__zp_asm constraint '" + constraint +
                      "' requires an operand",
                      zplus::DiagnosticCategory::Type);
                break;
            }
            const Type operandType =
                expressionType(*expression.arguments[index + 1]);
            if (constraint == "=r" || constraint == "=m") {
                if (operandType.kind != TypeKind::Pointer) {
                    error(*expression.arguments[index + 1],
                          "inline assembly output constraint requires a pointer operand",
                          zplus::DiagnosticCategory::Type);
                }
            } else if (constraint == "m" &&
                       operandType.kind != TypeKind::Pointer) {
                error(*expression.arguments[index + 1],
                      "inline assembly memory input requires a pointer operand",
                      zplus::DiagnosticCategory::Type);
            }
            index += 2;
        }
    }

    if (calleeIdentifier) {
        if (const BuiltinMetadata* builtin =
                builtinRegistry_.find(calleeIdentifier->name);
            builtin && builtin->signature.genericParameters.empty()) {
            const std::size_t parameterCount =
                builtin->signature.parameters.size();
            if (argumentTypes.size() < builtin->minimumArgumentCount()) {
                error(expression, builtin->name + " expects at least " +
                    std::to_string(builtin->minimumArgumentCount()) +
                    (builtin->minimumArgumentCount() == 1 ? " argument" : " arguments"),
                    zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            if ((!builtin->variadic && argumentTypes.size() > parameterCount) ||
                (parameterCount == 0 && !argumentTypes.empty())) {
                error(expression, "too many arguments to " + builtin->name,
                    zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }

            TypeSubstitution substitutions;
            bool validArguments = true;
            for (std::size_t i = 0; i < argumentTypes.size(); ++i) {
                if (parameterCount == 0) break;
                const Type& expected =
                    builtin->signature.parameters[std::min(i, parameterCount - 1)];
                if (builtin->name == "__zp_raw_free" &&
                    argumentTypes[i].kind == TypeKind::Null) {
                    continue;
                }
                if (builtin->name == "__zp_raw_realloc" && i == 0 &&
                    argumentTypes[i].kind == TypeKind::Null) {
                    continue;
                }
                if (builtin->name == "__zp_ptr_to_usize" &&
                    expected.kind == TypeKind::Pointer &&
                    argumentTypes[i].kind == TypeKind::Pointer) {
                    continue;
                }
                if (argumentTypes[i].kind == TypeKind::Unknown &&
                    expected.kind == TypeKind::Unknown) {
                    error(expression, builtin->name +
                        " argument " + std::to_string(i + 1) +
                        " has unresolved type 'unknown'",
                        zplus::DiagnosticCategory::Type);
                    validArguments = false;
                    continue;
                }
                if (expected.kind == TypeKind::Unknown) {
                    continue;
                }
                if (i == 0 && expected.kind == TypeKind::Array &&
                    argumentTypes[i].kind != TypeKind::Array &&
                    argumentTypes[i].kind != TypeKind::Unknown) {
                    error(expression, builtin->name +
                        " expects an array as its first argument",
                        zplus::DiagnosticCategory::Type);
                    validArguments = false;
                    continue;
                }
                if (!unify(expected, argumentTypes[i], substitutions)) {
                    if ((builtin->name == "insert" || builtin->name == "remove") &&
                        i == 1) {
                        error(expression, builtin->name +
                            " index must be a number",
                            zplus::DiagnosticCategory::Type);
                    } else if (i == 0 && parameterCount == 1) {
                        error(expression, builtin->name + " expects a " +
                            typeName(expected) + ", got '" +
                            typeName(argumentTypes[i]) + "'",
                            zplus::DiagnosticCategory::Type);
                    } else if (expected.kind == TypeKind::TypeParameter) {
                        error(expression, builtin->name + " value has type '" +
                            typeName(argumentTypes[i]) + "', expected '" +
                            typeName(substitute(expected, substitutions)) + "'",
                            zplus::DiagnosticCategory::Type);
                    } else {
                        error(expression, builtin->name + " argument " +
                            std::to_string(i + 1) + " has type '" +
                            typeName(argumentTypes[i]) + "', expected '" +
                            typeName(substitute(expected, substitutions)) + "'",
                            zplus::DiagnosticCategory::Type);
                    }
                    validArguments = false;
                }
            }
            if (!validArguments) return Type::unknown();

            if (builtin->name.rfind("__zp_atomic_", 0) == 0) {
                const auto readOrder = [&](std::size_t argumentIndex)
                    -> std::optional<std::int64_t> {
                    if (argumentIndex >= expression.arguments.size() ||
                        !expression.arguments[argumentIndex]) {
                        return std::nullopt;
                    }
                    std::int64_t order = 0;
                    if (!parseEnumInteger(
                            *expression.arguments[argumentIndex], order)) {
                        return std::nullopt;
                    }
                    return order;
                };
                const auto validateOrder = [&](std::size_t argumentIndex,
                                               std::uint32_t allowedMask,
                                               std::string_view role) {
                    const auto order = readOrder(argumentIndex);
                    if (!order) {
                        error(expression, builtin->name + " " +
                            std::string(role) +
                            " memory order must be a literal integer from 0 to 4",
                            zplus::DiagnosticCategory::Type);
                        return std::optional<std::int64_t>{};
                    }
                    if (*order < 0 || *order > 4 ||
                        (allowedMask & (1u << static_cast<unsigned>(*order))) == 0) {
                        error(expression, builtin->name + " has an invalid " +
                            std::string(role) + " memory order " +
                            std::to_string(*order),
                            zplus::DiagnosticCategory::Type);
                        return std::optional<std::int64_t>{};
                    }
                    return order;
                };

                constexpr std::uint32_t relaxedAcquireSequential =
                    (1u << 0) | (1u << 1) | (1u << 4);
                constexpr std::uint32_t relaxedReleaseSequential =
                    (1u << 0) | (1u << 2) | (1u << 4);
                constexpr std::uint32_t allMemoryOrders =
                    (1u << 0) | (1u << 1) | (1u << 2) |
                    (1u << 3) | (1u << 4);

                if (builtin->name == "__zp_atomic_load_u64") {
                    (void)validateOrder(1, relaxedAcquireSequential, "load");
                } else if (builtin->name == "__zp_atomic_store_u64") {
                    (void)validateOrder(2, relaxedReleaseSequential, "store");
                } else if (builtin->name ==
                           "__zp_atomic_compare_exchange_u64") {
                    const auto success =
                        validateOrder(3, allMemoryOrders, "success");
                    const auto failure =
                        validateOrder(4, relaxedAcquireSequential, "failure");
                    if (success && failure &&
                        ((*failure == 1 && *success != 1 &&
                          *success != 3 && *success != 4) ||
                         (*failure == 4 && *success != 4))) {
                        error(expression,
                            "__zp_atomic_compare_exchange_u64 failure memory "
                            "order cannot be stronger than its success order",
                            zplus::DiagnosticCategory::Type);
                    }
                } else {
                    (void)validateOrder(2, allMemoryOrders, "operation");
                }
            }

            if (!builtin->signature.returnType) return Type::voidType();
            return substitute(*builtin->signature.returnType, substitutions);
        }
    }

    if (calleeType.kind == TypeKind::Function &&
        calleeType.isInterruptFunction) {
        error(expression,
              "interrupt handlers cannot be called as ordinary functions",
              zplus::DiagnosticCategory::Semantic);
        return Type::unknown();
    }

    if (calleeType.kind == TypeKind::Unknown) {
        error(expression,
              "call target has unresolved type 'unknown'",
              zplus::DiagnosticCategory::Type);
        return Type::unknown();
    }

    if (calleeType.kind != TypeKind::Function) {
        error(expression, "expression is not callable");
        return Type::unknown();
    }

    const auto* memberCallee =
        as<zplus::ast::MemberExpression>(expression.callee.get());
    if (memberCallee && memberCallee->requiresReceiver) {
        expression.resolvedTypeArguments =
            memberCallee->resolvedGenericTypeArguments;
    } else {
        expression.resolvedTypeArguments.clear();
    }

    if (!calleeType.genericParameters.empty()) {
        const auto& genericParameters = calleeType.genericParameters;
        if (argumentTypes.size() > calleeType.parameters.size()) {
            error(expression, "too many arguments to generic function",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        if (argumentTypes.size() < calleeType.requiredParameterCount) {
            error(expression, "generic function expects at least " +
                std::to_string(calleeType.requiredParameterCount) +
                (calleeType.requiredParameterCount == 1
                    ? " argument" : " arguments"),
                zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        if (!expression.explicitTypeArguments.empty() &&
            expression.explicitTypeArguments.size() != genericParameters.size()) {
            error(expression, "generic function expects exactly " +
                std::to_string(genericParameters.size()) +
                " explicit type argument(s)",
                zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }

        const bool genericRead = calledBuiltin &&
            calledBuiltin->name == "read";
        if (genericRead && expression.explicitTypeArguments.size() == 1) {
            const TypeKind resultKind =
                resolvedExplicitTypeArguments.front().kind;
            if (resultKind != TypeKind::String &&
                resultKind != TypeKind::Int &&
                resultKind != TypeKind::Number &&
                resultKind != TypeKind::Boolean) {
                error(*expression.explicitTypeArguments.front(),
                      "read<T> supports only string, int, number, and bool",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
        }

        TypeSubstitution substitutions;
        if (genericRead && expression.explicitTypeArguments.empty()) {
            substitutions.emplace(genericParameters.front().id, Type::string());
        }
        if (!expression.explicitTypeArguments.empty()) {
            for (std::size_t index = 0;
                 index < expression.explicitTypeArguments.size(); ++index) {
                const Type& argument =
                    resolvedExplicitTypeArguments[index];
                const auto& parameter = genericParameters[index];
                bool satisfiesConstraints = true;
                for (const TypeConstraint constraint : parameter.constraints) {
                    if (!satisfiesConstraint(argument, constraint)) {
                        satisfiesConstraints = false;
                        break;
                    }
                }
                if (!satisfiesConstraints) {
                    error(*expression.explicitTypeArguments[index],
                          "type argument '" + typeName(argument) +
                              "' does not satisfy constraints for '" +
                              parameter.name + "'",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                substitutions.emplace(parameter.id, std::move(argument));
            }
        }

        const std::size_t count = std::min(
            argumentTypes.size(), calleeType.parameters.size());
        for (std::size_t index = 0; index < count; ++index) {
            if (!unify(calleeType.parameters[index], argumentTypes[index],
                       substitutions)) {
                if (genericRead) {
                    error(*expression.arguments[index],
                          "read prompt expects a string, got '" +
                              typeName(argumentTypes[index]) + "'",
                          zplus::DiagnosticCategory::Type);
                } else {
                    error(*expression.arguments[index],
                          "generic argument " + std::to_string(index + 1) +
                              " has type '" + typeName(argumentTypes[index]) +
                              "', which conflicts with parameter type '" +
                              typeName(calleeType.parameters[index]) + "'",
                          zplus::DiagnosticCategory::Type);
                }
                return Type::unknown();
            }
        }
        if (expectedReturnType &&
            expectedReturnType->kind != TypeKind::Unknown &&
            calleeType.returnType &&
            !unify(*calleeType.returnType, *expectedReturnType,
                   substitutions)) {
            error(expression, "generic return type cannot be inferred as '" +
                typeName(*expectedReturnType) + "'",
                zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }

        expression.resolvedTypeArguments.reserve(
            expression.resolvedTypeArguments.size() + genericParameters.size());
        for (const auto& parameter : genericParameters) {
            Type argument = substitute(
                Type::typeParameter(parameter.id, parameter.name,
                                    parameter.constraints),
                substitutions);
            if ((argument.kind == TypeKind::TypeParameter &&
                 argument.name == parameter.id) ||
                argument.kind == TypeKind::Unknown) {
                error(expression, "cannot infer generic type parameter '" +
                    parameter.name + "'",
                    zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            expression.resolvedTypeArguments.push_back(std::move(argument));
        }
        if (calleeType.returnType) {
            return substitute(*calleeType.returnType, substitutions);
        }
        return Type::voidType();
    }

    if (!expression.explicitTypeArguments.empty()) {
        error(expression, "type arguments were provided to a non-generic function",
              zplus::DiagnosticCategory::Type);
        return Type::unknown();
    }


    if (
        argumentTypes.size() >
        calleeType.parameters.size()
    ) {

        error(
            expression,
            "too many arguments"
        );

    } else if (argumentTypes.size() < calleeType.requiredParameterCount) {

        error(
            expression,
            "not enough arguments"
        );
    }


    const std::size_t count =
        argumentTypes.size() <
            calleeType.parameters.size()
            ? argumentTypes.size()
            : calleeType.parameters.size();

    for (
        std::size_t i = 0;
        i < count;
        ++i
    ) {

        if (
            !isAssignable(
                calleeType.parameters[i],
                argumentTypes[i]
            )
        ) {

            error(
                expression,
                "argument " +
                std::to_string(i + 1) +
                " has type '" +
                typeName(argumentTypes[i]) +
                "', expected '" +
                typeName(
                    calleeType.parameters[i]
                ) +
                "'"
            );
        }
    }

    if (
        calleeType.returnType
    ) {

        return *
            calleeType.returnType;
    }

    return Type::voidType();
}


Type Analyzer::typeOfMember(
    const zplus::ast::MemberExpression& expression
) {
    if (!expression.object) {

        error(
            expression,
            "missing object in member access"
        );

        return Type::unknown();
    }

    const auto* moduleIdentifier =
        as<zplus::ast::Identifier>(expression.object.get());

    if (moduleIdentifier) {
        const std::string namespaceFunctionName =
            moduleIdentifier->name + "::" + expression.member;
        if (const Symbol* namespaceFunction =
                findSymbol(namespaceFunctionName);
            namespaceFunction && namespaceFunction->isFunction) {
            const std::string sourceModule =
                moduleNameForFile(expression.location.sourceFile);
            if (!namespaceFunction->isPublic &&
                namespaceFunction->moduleName != sourceModule) {
                error(expression, "declaration '" + expression.member +
                                      "' is private to module '" +
                                      namespaceFunction->moduleName + "'");
                return Type::unknown();
            }
            expression.resolvedName = namespaceFunctionName;
            return namespaceFunction->type;
        }

        const std::string sourceModule =
            moduleNameForFile(expression.location.sourceFile);
        std::string enumKey = moduleIdentifier->name;
        if (!sourceModule.empty()) {
            const std::string localKey =
                sourceModule + "::" + moduleIdentifier->name;
            if (enumDeclarations_.contains(localKey)) enumKey = localKey;
        }

        const auto enumeration = enumDeclarations_.find(enumKey);
        if (enumeration != enumDeclarations_.end()) {
            const auto member = std::find_if(
                enumeration->second->values.begin(),
                enumeration->second->values.end(),
                [&expression](const auto& value) {
                    return value && value->name == expression.member;
                });
            if (member == enumeration->second->values.end()) {
                error(expression, "enum '" + enumeration->second->name +
                                      "' has no member '" + expression.member + "'");
                return Type::unknown();
            }
            expression.languageSymbolId = "member:" + enumKey + "." + expression.member;
            return Type::custom(
                enumeration->second->moduleName.empty()
                    ? enumeration->second->name
                    : enumeration->second->moduleName + "::" +
                          enumeration->second->name
            );
        }

        for (const auto& [key, candidate] : enumDeclarations_) {
            (void)key;
            if (candidate && candidate->moduleName == moduleIdentifier->name &&
                candidate->name == expression.member) {
                if (!candidate->isPublic &&
                    candidate->moduleName != sourceModule) {
                    error(expression,
                          "type '" + candidate->name + "' is private to module '" +
                              candidate->moduleName + "'",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
                expression.languageSymbolId = "member:" + candidate->moduleName + "::" +
                    candidate->name + "." + expression.member;
                return Type::custom(candidate->moduleName + "::" + candidate->name);
            }
        }
    }

    if (moduleIdentifier) {
        const Symbol* symbol =
            findModuleSymbol(moduleIdentifier->name, expression.member);
        if (symbol) {
            const std::string sourceModule =
                moduleNameForFile(expression.location.sourceFile);
            if (!symbol->isPublic &&
                moduleIdentifier->name != sourceModule) {
                error(expression, "declaration '" + expression.member +
                                      "' is private to module '" +
                                      moduleIdentifier->name + "'");
                return Type::unknown();
            }
            expression.resolvedName = symbol->bindingName.empty()
                ? symbol->name : symbol->bindingName;
            expression.languageSymbolId = expression.resolvedName;
            return symbol->type;
        }
    }

    Type objectType =
        expressionType(*expression.object);
    if (expression.pointerAccess) {
        if (objectType.kind != TypeKind::Pointer || !objectType.elementType) {
            error(expression, "pointer-member access requires a raw pointer",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        objectType = *objectType.elementType;
    }

    if (objectType.kind == TypeKind::Custom &&
        objectType.name == "Error" &&
        expression.member == "message") {
        return Type::string();
    }

    if (
        objectType.kind ==
        TypeKind::Unknown
    ) {
        return Type::unknown();
    }

    if (objectType.kind == TypeKind::Custom) {
        const auto enumeration = enumDeclarations_.find(objectType.name);
        if (enumeration != enumDeclarations_.end()) {
            const auto member = std::find_if(
                enumeration->second->values.begin(),
                enumeration->second->values.end(),
                [&expression](const auto& value) {
                    return value && value->name == expression.member;
                });
            if (member == enumeration->second->values.end()) {
                error(expression, "enum '" + enumeration->second->name +
                                      "' has no member '" + expression.member + "'");
                return Type::unknown();
            }
            expression.languageSymbolId = "member:" + objectType.name + "." +
                expression.member;
            return Type::custom(objectType.name);
        }
        const auto klass = classDeclarations_.find(objectType.name);
        if (klass != classDeclarations_.end()) {
            TypeSubstitution classSubstitution;
            const Type declarationType =
                klass->second->resolvedType.value_or(
                    Type::custom(objectType.name));
            const std::size_t classParameterCount =
                declarationType.arguments.size();
            if (objectType.arguments.size() != classParameterCount) {
                error(expression, "class type '" + typeName(objectType) +
                                      "' has invalid generic arguments",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            for (std::size_t index = 0; index < classParameterCount; ++index) {
                if (!unify(declarationType.arguments[index],
                           objectType.arguments[index], classSubstitution)) {
                    error(expression, "invalid type arguments for class '" +
                                          klass->second->name + "'",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
            }
            expression.resolvedGenericTypeArguments = objectType.arguments;
            const auto rejectInaccessible = [this, &expression, &klass](
                zplus::ast::MemberVisibility visibility,
                const std::string& memberName
            ) {
                if (visibility ==
                        zplus::ast::MemberVisibility::Public ||
                    currentClassName_ == klass->first) {
                    return false;
                }
                const bool protectedMember = visibility ==
                    zplus::ast::MemberVisibility::Protected;
                error(expression,
                      std::string(protectedMember ? "protected" : "private") +
                          " member '" + memberName + "' of class '" +
                          klass->second->name + "' is not accessible here",
                      zplus::DiagnosticCategory::Type);
                return true;
            };
            for (const auto& field : klass->second->fields) {
                if (field && field->name == expression.member) {
                    if (rejectInaccessible(field->visibility, field->name)) {
                        return Type::unknown();
                    }
                    const Type fieldType = field->resolvedType
                        ? *field->resolvedType
                        : field->type
                        ? resolveType(*field->type)
                        : (field->initializer
                               ? expressionType(*field->initializer)
                               : Type::unknown());
                    expression.languageSymbolId = "member:" + klass->first + "." +
                        expression.member;
                    return substitute(fieldType, classSubstitution);
                }
            }
            for (const auto& method : klass->second->methods) {
                if (!method || method->name != expression.member) continue;
                if (rejectInaccessible(method->memberVisibility, method->name)) {
                    return Type::unknown();
                }
                Type methodType = method->resolvedType.value_or(Type::function(
                    {}, method->returnType
                            ? resolveType(*method->returnType)
                            : Type::voidType()));
                for (Type& parameter : methodType.parameters) {
                    parameter = substitute(parameter, classSubstitution);
                }
                if (methodType.returnType) {
                    methodType.returnType = std::make_shared<Type>(
                        substitute(*methodType.returnType, classSubstitution));
                }
                if (methodType.genericParameters.size() >= classParameterCount) {
                    methodType.genericParameters.erase(
                        methodType.genericParameters.begin(),
                        methodType.genericParameters.begin() +
                            static_cast<std::ptrdiff_t>(classParameterCount));
                }
                expression.resolvedName = method->internalName.empty()
                    ? klass->second->name + "::" + method->name
                    : method->internalName;
                expression.languageSymbolId = expression.resolvedName;
                expression.requiresReceiver = true;
                return methodType;
            }
            error(expression, "class '" + klass->second->name +
                                  "' has no field or method '" +
                                  expression.member + "'");
            return Type::unknown();
        }
        const auto structure = structDeclarations_.find(objectType.name);
        if (structure != structDeclarations_.end()) {
            const Type declarationType =
                structure->second->resolvedType.value_or(
                    Type::custom(objectType.name));
            if (objectType.arguments.size() != declarationType.arguments.size()) {
                error(expression, "struct type '" + typeName(objectType) +
                                      "' has invalid generic arguments",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            TypeSubstitution substitutions;
            for (std::size_t index = 0;
                 index < declarationType.arguments.size(); ++index) {
                if (!unify(declarationType.arguments[index],
                           objectType.arguments[index], substitutions)) {
                    error(expression, "invalid type arguments for struct '" +
                                          structure->second->name + "'",
                          zplus::DiagnosticCategory::Type);
                    return Type::unknown();
                }
            }
            for (const auto& field : structure->second->fields) {
                if (field && field->name == expression.member) {
                    const Type fieldType = field->resolvedType
                        ? *field->resolvedType
                        : field->type
                        ? resolveType(*field->type)
                        : Type::unknown();
                    expression.languageSymbolId = "member:" + structure->first + "." +
                        expression.member;
                    return substitute(fieldType, substitutions);
                }
            }
            error(expression, "struct '" + structure->second->name +
                                  "' has no field '" + expression.member + "'");
            return Type::unknown();
        }
    }

    error(
        expression,
        "member access is not supported for type '" +
            typeName(objectType) + "'"
    );
    return Type::unknown();
}


Type Analyzer::typeOfIndex(
    const zplus::ast::IndexExpression& expression
) {

    if (
        !expression.object ||
        !expression.index
    ) {

        error(
            expression,
            "invalid index expression"
        );

        return Type::unknown();
    }

    Type objectType =
        expressionType(
            *expression.object
        );

    const std::optional<Type> previousExpectedType = expectedExpressionType_;
    if (objectType.kind == TypeKind::Pointer) {
        expectedExpressionType_ = Type::isize();
    }
    Type indexType = expressionType(*expression.index);
    expectedExpressionType_ = previousExpectedType;

    if (objectType.kind == TypeKind::Pointer &&
        unsafeDepth_ == 0) {
        error(expression,
              "raw pointer indexing requires an 'unsafe' block",
              zplus::DiagnosticCategory::Semantic);
    }

    const bool validIndex = objectType.kind == TypeKind::Pointer
        ? isIntegerType(indexType.kind)
        : isNumeric(indexType);
    if (!validIndex && !isUnknown(indexType)) {

        error(
            *expression.index,
            objectType.kind == TypeKind::Pointer
                ? "pointer index must be an integer"
                : "array index must be a number"
        );
    }

    if (objectType.kind == TypeKind::Tuple) {
        const auto* literal = as<zplus::ast::Literal>(expression.index.get());
        std::size_t tupleIndex = 0;
        bool constantIndex = literal &&
            literal->kind == zplus::ast::Literal::Kind::Number &&
            !literal->value.empty();
        if (constantIndex) {
            const char* begin = literal->value.data();
            const char* end = begin + literal->value.size();
            const auto parsed = std::from_chars(begin, end, tupleIndex);
            constantIndex = parsed.ec == std::errc{} && parsed.ptr == end;
        }
        if (!constantIndex) {
            error(*expression.index,
                  "tuple index must be a nonnegative integer literal",
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        if (tupleIndex >= objectType.arguments.size()) {
            error(*expression.index,
                  "tuple index " + std::to_string(tupleIndex) +
                      " is out of range for " + typeName(objectType),
                  zplus::DiagnosticCategory::Type);
            return Type::unknown();
        }
        return objectType.arguments[tupleIndex];
    }

    if (
        objectType.kind ==
        TypeKind::Array
    ) {

        if (objectType.elementType) {
            return *objectType.elementType;
        }
    }

    if (
        objectType.kind ==
        TypeKind::Pointer
    ) {

        if (objectType.elementType) {
            if (!nativeSizeOf(*objectType.elementType) ||
                *nativeSizeOf(*objectType.elementType) == 0) {
                error(expression,
                      "pointer indexing requires a pointee with a verified "
                      "native size; aggregate layouts are not implemented",
                      zplus::DiagnosticCategory::Type);
                return Type::unknown();
            }
            return *objectType.elementType;
        }
    }

    if (
        objectType.kind !=
        TypeKind::Unknown
    ) {

        error(
            expression,
            "value is not indexable"
        );
    }

    return Type::unknown();
}


Type Analyzer::typeOfArray(
    const zplus::ast::ArrayExpression& expression
) {

    if (currentInterruptFunction_) {
        error(expression,
              "interrupt handlers cannot allocate managed arrays",
              zplus::DiagnosticCategory::Semantic);
        return Type::unknown();
    }

    if (expression.elements.empty()) {
        if (expectedExpressionType_ &&
            expectedExpressionType_->kind == TypeKind::Array) {
            return *expectedExpressionType_;
        }
        return Type::array(
            Type::unknown()
        );
    }

    const Type* expected = expectedExpressionType_ &&
        expectedExpressionType_->kind == TypeKind::Array
        ? &*expectedExpressionType_
        : nullptr;
    Type elementType = Type::unknown();
    bool hasConcreteElement = false;
    bool hasUnknownElement = false;

    for (const auto& element :
         expression.elements) {

        if (!element) {
            continue;
        }

        const std::optional<Type> previousExpectedType =
            expectedExpressionType_;
        if (expected && expected->elementType) {
            expectedExpressionType_ = *expected->elementType;
        }
        Type currentType = expressionType(*element);
        expectedExpressionType_ = previousExpectedType;

        if (isUnknown(currentType)) {
            hasUnknownElement = true;
            continue;
        }

        if (!hasConcreteElement) {
            elementType = currentType;
            hasConcreteElement = true;
            continue;
        }

        if (
            !typesEqual(
                elementType,
                currentType
            )
        ) {

            error(
                *element,
                "array elements must have compatible types"
            );
        }
    }

    if (expected && expected->fixedArrayLength &&
        expression.elements.size() == *expected->fixedArrayLength &&
        hasConcreteElement &&
        expected->elementType &&
        typesEqual(*expected->elementType, elementType)) {
        return *expected;
    }
    return Type::array(
        hasUnknownElement ? Type::unknown() : std::move(elementType)
    );
}

Type Analyzer::typeOfTuple(
    const zplus::ast::TupleExpression& expression
) {
    if (currentInterruptFunction_) {
        error(expression,
              "interrupt handlers cannot allocate managed tuples",
              zplus::DiagnosticCategory::Semantic);
        return Type::unknown();
    }

    const Type* expected = expectedExpressionType_ &&
        expectedExpressionType_->kind == TypeKind::Tuple
        ? &*expectedExpressionType_
        : nullptr;
    if (expected && expected->arguments.size() != expression.elements.size()) {
        error(expression,
              "tuple has " + std::to_string(expression.elements.size()) +
                  " elements but the expected type has " +
                  std::to_string(expected->arguments.size()),
              zplus::DiagnosticCategory::Type);
    }

    std::vector<Type> elementTypes;
    elementTypes.reserve(expression.elements.size());
    for (std::size_t index = 0; index < expression.elements.size(); ++index) {
        const auto& element = expression.elements[index];
        if (!element) {
            elementTypes.push_back(Type::unknown());
            continue;
        }
        const std::optional<Type> previousExpected = expectedExpressionType_;
        if (expected && index < expected->arguments.size()) {
            expectedExpressionType_ = expected->arguments[index];
        }
        Type elementType = expressionType(*element);
        expectedExpressionType_ = previousExpected;
        if (expected && index < expected->arguments.size() &&
            !isAssignable(expected->arguments[index], elementType) &&
            !isUnknown(elementType)) {
            error(*element,
                  "tuple element " + std::to_string(index + 1) +
                      " has type '" + typeName(elementType) +
                      "', expected '" + typeName(expected->arguments[index]) + "'",
                  zplus::DiagnosticCategory::Type);
        }
        elementTypes.push_back(std::move(elementType));
    }
    return Type::tuple(std::move(elementTypes));
}


bool Analyzer::isValidAssignmentTarget(
    const zplus::ast::Expression& target
) const {

    if (
        as<
            zplus::ast::Identifier
        >(&target)
    ) {
        return true;
    }

    if (
        as<
            zplus::ast::MemberExpression
        >(&target)
    ) {
        return true;
    }

    if (
        as<
            zplus::ast::IndexExpression
        >(&target)
    ) {
        return true;
    }

    if (const auto* unary =
            as<zplus::ast::UnaryExpression>(&target)) {
        return unary->operatorType == zplus::TokenType::Star;
    }

    return false;
}

Type Analyzer::targetType(
    const zplus::ast::Expression& target
) {

    if (
        const auto* identifier =
            as<
                zplus::ast::Identifier
            >(&target)
    ) {

        Symbol* symbol =
            findSymbol(
                identifier->name
            );

        if (!symbol) {

            error(
                *identifier,
                "undefined variable '" +
                identifier->name +
                "'"
            );

            return Type::unknown();
        }

        identifier->bindingName = symbol->bindingName.empty()
            ? symbol->name
            : symbol->bindingName;
        return symbol->type;
    }

    if (
        const auto* index =
            as<
                zplus::ast::IndexExpression
            >(&target)
    ) {
        const Type result = typeOfIndex(*index);
        index->resolvedType = result;
        return result;
    }

    if (
        const auto* member =
            as<
                zplus::ast::MemberExpression
            >(&target)
    ) {
        const Type result = typeOfMember(*member);
        member->resolvedType = result;
        return result;
    }

    if (const auto* unary =
            as<zplus::ast::UnaryExpression>(&target);
        unary && unary->operatorType == zplus::TokenType::Star) {
        const Type result = typeOfUnary(*unary);
        unary->resolvedType = result;
        return result;
    }

    return Type::unknown();
}

} // namespace zplus::semantic
