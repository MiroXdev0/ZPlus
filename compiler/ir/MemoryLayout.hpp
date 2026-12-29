#pragma once

#include "IR.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace zplus::ir {

struct AggregateLayout {
    std::size_t size = 0;
    std::size_t alignment = 1;
    std::vector<std::size_t> fieldOffsets;
    std::vector<std::size_t> fieldSizes;
    std::vector<std::size_t> fieldAlignments;
};

// Layout values are target properties. The current native targets are x86-64;
// callers can pass another pointer width when validating an object target.
class MemoryLayoutCalculator {
public:
    explicit MemoryLayoutCalculator(const Module& module,
                                    std::size_t pointerSize = 8)
        : module_(module), pointerSize_(pointerSize) {
        if (pointerSize_ != 4 && pointerSize_ != 8) {
            throw std::invalid_argument("unsupported target pointer size");
        }
    }

    AggregateLayout layoutOf(const zplus::semantic::Type& type) const {
        std::unordered_set<std::string> active;
        return layout(type, active);
    }

    std::size_t sizeOf(const zplus::semantic::Type& type) const {
        return layoutOf(type).size;
    }

    std::size_t alignOf(const zplus::semantic::Type& type) const {
        return layoutOf(type).alignment;
    }

    std::size_t offsetOf(const zplus::semantic::Type& type,
                         const std::string& fieldName) const {
        if (type.kind != zplus::semantic::TypeKind::Custom) {
            throw std::invalid_argument("offsetof requires a struct type");
        }
        const StructType* structure = module_.findStructType(type.name);
        if (!structure) throw std::invalid_argument("unknown struct type '" + type.name + "'");
        const AggregateLayout aggregate = layoutOf(type);
        for (std::size_t index = 0; index < structure->fields.size(); ++index) {
            if (structure->fields[index].name == fieldName) {
                return aggregate.fieldOffsets[index];
            }
        }
        throw std::invalid_argument("struct '" + type.name +
                                    "' has no field '" + fieldName + "'");
    }

private:
    static bool isPowerOfTwo(std::size_t value) {
        return value != 0 && (value & (value - 1)) == 0;
    }

    static std::size_t roundUp(std::size_t value, std::size_t alignment) {
        if (!isPowerOfTwo(alignment)) {
            throw std::invalid_argument("alignment must be a positive power of two");
        }
        const std::size_t remainder = value & (alignment - 1);
        if (remainder == 0) return value;
        const std::size_t padding = alignment - remainder;
        if (value > std::numeric_limits<std::size_t>::max() - padding) {
            throw std::overflow_error("aggregate memory layout size overflow");
        }
        return value + padding;
    }

    AggregateLayout layout(const zplus::semantic::Type& type,
                           std::unordered_set<std::string>& active) const {
        using zplus::semantic::TypeKind;
        AggregateLayout result;
        switch (type.kind) {
            case TypeKind::Void:
            case TypeKind::Null:
                return result;
            case TypeKind::Boolean:
            case TypeKind::I8:
            case TypeKind::U8:
                result.size = 1; result.alignment = 1; return result;
            case TypeKind::I16:
            case TypeKind::U16:
                result.size = 2; result.alignment = 2; return result;
            case TypeKind::I32:
            case TypeKind::U32:
            case TypeKind::Character:
                result.size = 4; result.alignment = 4; return result;
            case TypeKind::Number:
            case TypeKind::Int:
            case TypeKind::I64:
            case TypeKind::U64:
            case TypeKind::ISize:
            case TypeKind::USize:
            case TypeKind::Pointer:
            case TypeKind::String:
            case TypeKind::Function:
            case TypeKind::Optional:
                result.size = pointerSize_;
                result.alignment = pointerSize_;
                return result;
            case TypeKind::Array:
                if (!type.fixedArrayLength) {
                    result.size = pointerSize_;
                    result.alignment = pointerSize_;
                    return result;
                }
                if (!type.elementType) {
                    throw std::invalid_argument("fixed array is missing its element type");
                }
                result = layout(*type.elementType, active);
                if (*type.fixedArrayLength != 0 && result.size >
                    std::numeric_limits<std::size_t>::max() /
                        *type.fixedArrayLength) {
                    throw std::overflow_error("fixed array layout size overflow");
                }
                result.size *= *type.fixedArrayLength;
                result.fieldOffsets.clear();
                result.fieldSizes.clear();
                result.fieldAlignments.clear();
                return result;
            case TypeKind::Custom:
                break;
            default:
                throw std::invalid_argument("type '" +
                    zplus::semantic::typeName(type) +
                    "' does not have a fixed native memory layout");
        }

        const StructType* structure = module_.findStructType(type.name);
        if (!structure) {
            const std::string className = "class:" + type.name;
            if (std::find(module_.types.begin(), module_.types.end(), className) !=
                module_.types.end()) {
                result.size = pointerSize_;
                result.alignment = pointerSize_;
                return result;
            }
            throw std::invalid_argument("unknown struct type '" + type.name + "'");
        }
        if (!structure->nativeLayout) {
            throw std::invalid_argument("managed struct '" + type.name +
                "' does not have a native memory layout; declare it with 'native'");
        }
        const std::string key = zplus::semantic::typeName(type);
        if (!active.insert(key).second) {
            throw std::invalid_argument("recursive by-value struct layout for '" + key + "'");
        }
        struct ActiveGuard {
            std::unordered_set<std::string>& active;
            std::string key;
            ~ActiveGuard() { active.erase(key); }
        } activeGuard{active, key};

        zplus::semantic::TypeSubstitution substitutions;
        for (std::size_t index = 0;
             index < structure->genericParameters.size() &&
             index < type.arguments.size(); ++index) {
            substitutions.emplace(structure->genericParameters[index].id,
                                  type.arguments[index]);
        }
        std::size_t cursor = 0;
        std::size_t aggregateAlignment = structure->packed ? 1 : 1;
        result.fieldOffsets.reserve(structure->fields.size());
        result.fieldSizes.reserve(structure->fields.size());
        result.fieldAlignments.reserve(structure->fields.size());
        for (const StructField& field : structure->fields) {
            const zplus::semantic::Type fieldType =
                substitutions.empty() ? field.type
                                      : zplus::semantic::substitute(field.type, substitutions);
            const AggregateLayout fieldLayout = layout(fieldType, active);
            std::size_t fieldAlignment = structure->packed ? 1 : fieldLayout.alignment;
            if (field.explicitAlignment != 0) {
                if (!isPowerOfTwo(field.explicitAlignment)) {
                    throw std::invalid_argument("field '" + field.name +
                        "' alignment must be a positive power of two");
                }
                fieldAlignment = std::max(fieldAlignment, field.explicitAlignment);
            }
            cursor = roundUp(cursor, fieldAlignment);
            result.fieldOffsets.push_back(cursor);
            result.fieldSizes.push_back(fieldLayout.size);
            result.fieldAlignments.push_back(fieldAlignment);
            if (fieldLayout.size > std::numeric_limits<std::size_t>::max() - cursor) {
                throw std::overflow_error("aggregate memory layout size overflow");
            }
            cursor += fieldLayout.size;
            aggregateAlignment = std::max(aggregateAlignment, fieldAlignment);
        }
        if (structure->explicitAlignment != 0) {
            if (!isPowerOfTwo(structure->explicitAlignment)) {
                throw std::invalid_argument("struct alignment must be a positive power of two");
            }
            aggregateAlignment = std::max(aggregateAlignment,
                                          structure->explicitAlignment);
        }
        result.alignment = aggregateAlignment;
        result.size = roundUp(cursor, aggregateAlignment);
        return result;
    }

    const Module& module_;
    std::size_t pointerSize_;
};

} // namespace zplus::ir
