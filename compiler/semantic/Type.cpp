#include "Type.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace zplus::semantic {
namespace {

bool containsTypeParameter(const Type& type, const std::string& name) {
    if (type.kind == TypeKind::TypeParameter && type.name == name) {
        return true;
    }
    if (type.elementType && containsTypeParameter(*type.elementType, name)) {
        return true;
    }
    for (const Type& argument : type.arguments) {
        if (containsTypeParameter(argument, name)) return true;
    }
    for (const Type& parameter : type.parameters) {
        if (containsTypeParameter(parameter, name)) return true;
    }
    return type.returnType && containsTypeParameter(*type.returnType, name);
}

bool containsUnknown(const Type& type) {
    if (type.kind == TypeKind::Unknown) return true;
    if (type.elementType && containsUnknown(*type.elementType)) return true;
    for (const Type& argument : type.arguments) {
        if (containsUnknown(argument)) return true;
    }
    for (const Type& parameter : type.parameters) {
        if (containsUnknown(parameter)) return true;
    }
    return type.returnType && containsUnknown(*type.returnType);
}

Type substituteImpl(
    const Type& type,
    const TypeSubstitution& substitutions,
    std::unordered_set<std::string>& expanding
) {
    if (type.kind == TypeKind::TypeParameter) {
        const auto found = substitutions.find(type.name);
        if (found == substitutions.end()) return type;
        if (!expanding.insert(type.name).second) return Type::unknown();
        Type result = substituteImpl(found->second, substitutions, expanding);
        expanding.erase(type.name);
        return result;
    }

    Type result = type;
    if (type.elementType) {
        result.elementType =
            std::make_shared<Type>(
                substituteImpl(*type.elementType, substitutions, expanding));
    }
    for (Type& argument : result.arguments) {
        argument = substituteImpl(argument, substitutions, expanding);
    }
    for (Type& parameter : result.parameters) {
        parameter = substituteImpl(parameter, substitutions, expanding);
    }
    if (type.returnType) {
        result.returnType =
            std::make_shared<Type>(
                substituteImpl(*type.returnType, substitutions, expanding));
    }
    return result;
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

bool unifyImpl(
    const Type& pattern,
    const Type& actual,
    TypeSubstitution& substitutions,
    std::unordered_set<std::string>& resolving
) {
    if (pattern.kind == TypeKind::Unknown ||
        actual.kind == TypeKind::Unknown) return false;
    if (pattern.kind == TypeKind::TypeParameter) {
        for (const TypeConstraint constraint : pattern.constraints) {
            if (!satisfiesConstraint(actual, constraint)) return false;
        }
        if (actual.kind == TypeKind::TypeParameter &&
            actual.name == pattern.name) {
            return true;
        }
        const auto found = substitutions.find(pattern.name);
        if (found != substitutions.end()) {
            if (!resolving.insert(pattern.name).second) return false;
            const bool compatible =
                unifyImpl(found->second, actual, substitutions, resolving);
            resolving.erase(pattern.name);
            return compatible;
        }
        if (containsTypeParameter(actual, pattern.name)) {
            return false;
        }
        substitutions.emplace(pattern.name, actual);
        return true;
    }
    if (pattern.kind != actual.kind) return false;

    if (pattern.kind == TypeKind::Array || pattern.kind == TypeKind::Pointer ||
        pattern.kind == TypeKind::Optional) {
        if (pattern.kind == TypeKind::Array &&
            pattern.fixedArrayLength != actual.fixedArrayLength) return false;
        return !pattern.elementType || !actual.elementType ||
            unifyImpl(*pattern.elementType, *actual.elementType,
                      substitutions, resolving);
    }
    if (pattern.kind == TypeKind::Custom) {
        if (pattern.name != actual.name ||
            pattern.arguments.size() != actual.arguments.size()) {
            return false;
        }
        for (std::size_t i = 0; i < pattern.arguments.size(); ++i) {
            if (!unifyImpl(pattern.arguments[i], actual.arguments[i],
                           substitutions, resolving)) {
                return false;
            }
        }
        return true;
    }
    if (pattern.kind == TypeKind::Tuple) {
        if (pattern.arguments.size() != actual.arguments.size()) return false;
        for (std::size_t i = 0; i < pattern.arguments.size(); ++i) {
            if (!unifyImpl(pattern.arguments[i], actual.arguments[i],
                           substitutions, resolving)) {
                return false;
            }
        }
        return true;
    }
    if (pattern.kind == TypeKind::Function) {
        if (pattern.parameters.size() != actual.parameters.size() ||
            pattern.requiredParameterCount != actual.requiredParameterCount ||
            pattern.isInterruptFunction != actual.isInterruptFunction ||
            !pattern.returnType || !actual.returnType) {
            return false;
        }
        for (std::size_t i = 0; i < pattern.parameters.size(); ++i) {
            if (!unifyImpl(pattern.parameters[i], actual.parameters[i],
                           substitutions, resolving)) {
                return false;
            }
        }
        return unifyImpl(*pattern.returnType, *actual.returnType,
                         substitutions, resolving);
    }
    return true;
}

} // namespace

Type Type::typeParameter(
    std::string parameterName,
    std::string parameterDisplayName,
    std::vector<TypeConstraint> parameterConstraints
) {
    Type type(TypeKind::TypeParameter);
    type.name = std::move(parameterName);
    type.displayName = parameterDisplayName.empty()
        ? type.name
        : std::move(parameterDisplayName);
    type.constraints = std::move(parameterConstraints);
    return type;
}

Type Type::custom(std::string typeName, std::vector<Type> typeArguments) {
    Type type(TypeKind::Custom);
    type.name = std::move(typeName);
    type.arguments = std::move(typeArguments);
    return type;
}

Type Type::tuple(std::vector<Type> elements) {
    Type type(TypeKind::Tuple);
    type.arguments = std::move(elements);
    return type;
}

Type Type::array(const Type& element) {
    Type type(TypeKind::Array);
    type.elementType = std::make_shared<Type>(element);
    return type;
}

Type Type::array(Type&& element) {
    Type type(TypeKind::Array);
    type.elementType = std::make_shared<Type>(std::move(element));
    return type;
}

Type Type::fixedArray(const Type& element, std::size_t length) {
    Type type = Type::array(element);
    type.fixedArrayLength = length;
    return type;
}

Type Type::optional(const Type& element) {
    Type type(TypeKind::Optional);
    type.elementType = std::make_shared<Type>(element);
    return type;
}

Type Type::pointer(const Type& element) {
    Type type(TypeKind::Pointer);
    type.elementType = std::make_shared<Type>(element);
    return type;
}

Type Type::pointer(Type&& element) {
    Type type(TypeKind::Pointer);
    type.elementType = std::make_shared<Type>(std::move(element));
    return type;
}

Type Type::i8() { return Type(TypeKind::I8); }
Type Type::i16() { return Type(TypeKind::I16); }
Type Type::i32() { return Type(TypeKind::I32); }
Type Type::i64() { return Type(TypeKind::I64); }
Type Type::u8() { return Type(TypeKind::U8); }
Type Type::u16() { return Type(TypeKind::U16); }
Type Type::u32() { return Type(TypeKind::U32); }
Type Type::u64() { return Type(TypeKind::U64); }
Type Type::isize() { return Type(TypeKind::ISize); }
Type Type::usize() { return Type(TypeKind::USize); }

Type Type::function(
    std::vector<Type> functionParameters,
    const Type& result,
    std::vector<GenericTypeParameter> typeParameters,
    bool interruptFunction
) {
    Type type(TypeKind::Function);
    type.parameters = std::move(functionParameters);
    type.genericParameters = std::move(typeParameters);
    type.requiredParameterCount = type.parameters.size();
    type.isInterruptFunction = interruptFunction;
    type.callingConvention = CallingConvention::Target;
    type.returnType = std::make_shared<Type>(result);
    return type;
}

Type Type::function(
    std::vector<Type> functionParameters,
    Type&& result,
    std::vector<GenericTypeParameter> typeParameters,
    bool interruptFunction
) {
    Type type(TypeKind::Function);
    type.parameters = std::move(functionParameters);
    type.genericParameters = std::move(typeParameters);
    type.requiredParameterCount = type.parameters.size();
    type.isInterruptFunction = interruptFunction;
    type.returnType = std::make_shared<Type>(std::move(result));
    return type;
}

bool isIntegerType(TypeKind kind) {
    return kind == TypeKind::Int ||
        (kind >= TypeKind::I8 && kind <= TypeKind::USize);
}

bool isSignedIntegerType(TypeKind kind) {
    return kind == TypeKind::Int || kind == TypeKind::I8 ||
        kind == TypeKind::I16 || kind == TypeKind::I32 ||
        kind == TypeKind::I64 || kind == TypeKind::ISize;
}

unsigned integerWidthBits(TypeKind kind) {
    switch (kind) {
        case TypeKind::I8:
        case TypeKind::U8: return 8;
        case TypeKind::I16:
        case TypeKind::U16: return 16;
        case TypeKind::I32:
        case TypeKind::U32: return 32;
        case TypeKind::Int:
        case TypeKind::I64:
        case TypeKind::U64:
        case TypeKind::ISize:
        case TypeKind::USize: return 64;
        default: return 0;
    }
}

Type commonIntegerType(const Type& left, const Type& right) {
    if (!isIntegerType(left.kind) || !isIntegerType(right.kind)) {
        return Type::unknown();
    }
    const bool leftSigned = isSignedIntegerType(left.kind);
    const bool rightSigned = isSignedIntegerType(right.kind);
    const unsigned leftWidth = integerWidthBits(left.kind);
    const unsigned rightWidth = integerWidthBits(right.kind);
    if (left.kind == TypeKind::USize && !leftSigned && !rightSigned &&
        rightWidth == leftWidth) return Type::usize();
    if (right.kind == TypeKind::USize && !leftSigned && !rightSigned &&
        leftWidth == rightWidth) return Type::usize();
    if (left.kind == TypeKind::ISize && leftSigned && rightSigned &&
        rightWidth == leftWidth) return Type::isize();
    if (right.kind == TypeKind::ISize && leftSigned && rightSigned &&
        leftWidth == rightWidth) return Type::isize();
    if (leftSigned != rightSigned) {
        const Type& signedType = leftSigned ? left : right;
        const Type& unsignedType = leftSigned ? right : left;
        if (integerWidthBits(signedType.kind) <=
            integerWidthBits(unsignedType.kind)) {
            return Type::unknown();
        }
        return signedType;
    }

    const unsigned width = std::max(leftWidth, rightWidth);
    if (leftSigned) {
        if (width == 8) return Type::i8();
        if (width == 16) return Type::i16();
        if (width == 32) return Type::i32();
        if (left.kind == TypeKind::Int || right.kind == TypeKind::Int) {
            return Type::intType();
        }
        return Type::i64();
    }
    if (width == 8) return Type::u8();
    if (width == 16) return Type::u16();
    if (width == 32) return Type::u32();
    return Type::u64();
}

std::string typeName(const Type& type) {
    switch (type.kind) {
        case TypeKind::Unknown: return "unknown";
        case TypeKind::Number: return "number";
        case TypeKind::Int: return "int";
        case TypeKind::String: return "string";
        case TypeKind::Character: return "char";
        case TypeKind::Boolean: return "boolean";
        case TypeKind::Void: return "void";
        case TypeKind::Null: return "null";
        case TypeKind::Custom: {
            std::string result = type.name;
            if (!type.arguments.empty()) {
                result += "<";
                for (std::size_t i = 0; i < type.arguments.size(); ++i) {
                    if (i != 0) result += ", ";
                    result += typeName(type.arguments[i]);
                }
                result += ">";
            }
            return result;
        }
        case TypeKind::TypeParameter:
            return type.displayName.empty() ? type.name : type.displayName;
        case TypeKind::Array:
            return (type.elementType ? typeName(*type.elementType) : "unknown") +
                (type.fixedArrayLength
                    ? "[" + std::to_string(*type.fixedArrayLength) + "]"
                    : "[]");
        case TypeKind::Tuple: {
            std::string result = "(";
            for (std::size_t i = 0; i < type.arguments.size(); ++i) {
                if (i != 0) result += ", ";
                result += typeName(type.arguments[i]);
            }
            return result + ")";
        }
        case TypeKind::Optional:
            return (type.elementType ? typeName(*type.elementType) : "unknown") + "?";
        case TypeKind::Pointer:
            return (type.elementType ? typeName(*type.elementType) : "unknown") + "*";
        case TypeKind::I8: return "i8";
        case TypeKind::I16: return "i16";
        case TypeKind::I32: return "i32";
        case TypeKind::I64: return "i64";
        case TypeKind::U8: return "u8";
        case TypeKind::U16: return "u16";
        case TypeKind::U32: return "u32";
        case TypeKind::U64: return "u64";
        case TypeKind::ISize: return "isize";
        case TypeKind::USize: return "usize";
        case TypeKind::Function:
            return "function";
    }
    return "unknown";
}

bool typesEqual(const Type& left, const Type& right) {
    if (left.kind == TypeKind::Unknown || right.kind == TypeKind::Unknown) {
        return left.kind == right.kind;
    }
    if (left.kind != right.kind) return false;

    if (left.kind == TypeKind::Custom || left.kind == TypeKind::TypeParameter) {
        if (left.name != right.name || left.arguments.size() != right.arguments.size()) {
            return false;
        }
        for (std::size_t i = 0; i < left.arguments.size(); ++i) {
            if (!typesEqual(left.arguments[i], right.arguments[i])) return false;
        }
        return true;
    }
    if (left.kind == TypeKind::Tuple) {
        if (left.arguments.size() != right.arguments.size()) return false;
        for (std::size_t i = 0; i < left.arguments.size(); ++i) {
            if (!typesEqual(left.arguments[i], right.arguments[i])) return false;
        }
        return true;
    }
    if (left.kind == TypeKind::Array || left.kind == TypeKind::Pointer ||
        left.kind == TypeKind::Optional) {
        if (left.kind == TypeKind::Array &&
            left.fixedArrayLength != right.fixedArrayLength) return false;
        return !left.elementType || !right.elementType ||
            typesEqual(*left.elementType, *right.elementType);
    }
    if (left.kind == TypeKind::Function) {
        if (left.parameters.size() != right.parameters.size() ||
            left.requiredParameterCount != right.requiredParameterCount ||
            left.genericParameters.size() != right.genericParameters.size() ||
            left.isInterruptFunction != right.isInterruptFunction ||
            left.callingConvention != right.callingConvention) {
            return false;
        }
        for (std::size_t i = 0; i < left.parameters.size(); ++i) {
            if (!typesEqual(left.parameters[i], right.parameters[i])) return false;
        }
        for (std::size_t i = 0; i < left.genericParameters.size(); ++i) {
            if (left.genericParameters[i].constraints !=
                right.genericParameters[i].constraints) {
                return false;
            }
        }
        return !left.returnType || !right.returnType ||
            typesEqual(*left.returnType, *right.returnType);
    }
    return true;
}

bool isAssignable(const Type& target, const Type& value) {
    if (target.kind == TypeKind::Unknown) return false;
    if (value.kind == TypeKind::Unknown) return false;
    if (target.kind == TypeKind::Optional) {
        if (value.kind == TypeKind::Null) return true;
        return target.elementType &&
            typesEqual(*target.elementType, value);
    }
    if (containsUnknown(value)) return false;
    if (value.kind == TypeKind::Null &&
        (target.kind == TypeKind::Pointer || target.kind == TypeKind::Function)) {
        return true;
    }
    return typesEqual(target, value) ||
        (value.kind == TypeKind::Null && target.kind == TypeKind::Pointer);
}

Type substitute(const Type& type, const TypeSubstitution& substitutions) {
    std::unordered_set<std::string> expanding;
    return substituteImpl(type, substitutions, expanding);
}

bool unify(const Type& pattern, const Type& actual, TypeSubstitution& substitutions) {
    std::unordered_set<std::string> resolving;
    TypeSubstitution candidate = substitutions;
    if (!unifyImpl(pattern, actual, candidate, resolving)) return false;
    substitutions = std::move(candidate);
    return true;
}

} // namespace zplus::semantic
