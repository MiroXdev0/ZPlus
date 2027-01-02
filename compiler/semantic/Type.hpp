#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace zplus::semantic {

enum class TypeKind {
    Unknown,
    Number,
    Int,
    String,
    Character,
    Boolean,
    Void,
    Null,
    Optional,
    Array,
    Tuple,
    Pointer,
    I8,
    I16,
    I32,
    I64,
    U8,
    U16,
    U32,
    U64,
    ISize,
    USize,
    Function,
    Custom,
    TypeParameter
};

enum class TypeConstraint {
    Numeric,
    Equatable
};

enum class CallingConvention {
    Target,
    SystemVAMD64,
    MicrosoftX64
};

struct GenericTypeParameter {
    std::string id;
    std::string name;
    std::vector<TypeConstraint> constraints;
};

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::string name;
    std::shared_ptr<Type> elementType;
    std::optional<std::size_t> fixedArrayLength;
    std::vector<Type> arguments;
    std::vector<Type> parameters;
    std::vector<GenericTypeParameter> genericParameters;
    std::vector<TypeConstraint> constraints;
    std::string displayName;
    std::size_t requiredParameterCount = 0;
    bool isInterruptFunction = false;
    bool isClosureFunction = false;
    CallingConvention callingConvention = CallingConvention::Target;
    std::shared_ptr<Type> returnType;

    Type() = default;
    explicit Type(TypeKind value) : kind(value) {}

    static Type unknown() { return Type(TypeKind::Unknown); }
    static Type number() { return Type(TypeKind::Number); }
    static Type intType() { return Type(TypeKind::Int); }
    static Type string() { return Type(TypeKind::String); }
    static Type character() { return Type(TypeKind::Character); }
    static Type boolean() { return Type(TypeKind::Boolean); }
    static Type voidType() { return Type(TypeKind::Void); }
    static Type null() { return Type(TypeKind::Null); }
    static Type optional(const Type& element);
    static Type typeParameter(
        std::string name,
        std::string displayName = {},
        std::vector<TypeConstraint> constraints = {}
    );
    static Type custom(std::string name, std::vector<Type> arguments = {});
    static Type tuple(std::vector<Type> elements);
    static Type array(const Type& element);
    static Type array(Type&& element);
    static Type fixedArray(const Type& element, std::size_t length);
    static Type pointer(const Type& element);
    static Type pointer(Type&& element);
    static Type i8();
    static Type i16();
    static Type i32();
    static Type i64();
    static Type u8();
    static Type u16();
    static Type u32();
    static Type u64();
    static Type isize();
    static Type usize();
    static Type function(
        std::vector<Type> parameters,
        const Type& returnType,
        std::vector<GenericTypeParameter> genericParameters = {},
        bool interruptFunction = false
    );
    static Type function(
        std::vector<Type> parameters,
        Type&& returnType,
        std::vector<GenericTypeParameter> genericParameters = {},
        bool interruptFunction = false
    );
};

using TypeSubstitution = std::unordered_map<std::string, Type>;

std::string typeName(const Type& type);
bool isIntegerType(TypeKind kind);
bool isSignedIntegerType(TypeKind kind);
unsigned integerWidthBits(TypeKind kind);
Type commonIntegerType(const Type& left, const Type& right);
bool typesEqual(const Type& left, const Type& right);
bool isAssignable(const Type& target, const Type& value);
Type substitute(const Type& type, const TypeSubstitution& substitutions);
bool unify(const Type& pattern, const Type& actual, TypeSubstitution& substitutions);

} // namespace zplus::semantic
