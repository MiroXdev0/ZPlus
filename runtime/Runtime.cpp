#include "Runtime.hpp"

#include "../compiler/NumericLiteral.hpp"
#include "../compiler/ir/IR.hpp"
#include "../compiler/ir/IRVerifier.hpp"
#include "../compiler/ir/MemoryLayout.hpp"
#include "Input.hpp"
#include "NumericFormat.hpp"
#include "../ZPGraphics/ZGraphics.hpp"
#include "audio/Audio.hpp"
#include "physics/Physics.hpp"
#include "StandardLibrary.hpp"
#include "Json.hpp"
#include "Http.hpp"
#include "Web.hpp"
#include "SQLite.hpp"
#include "DataFormats.hpp"
#include "Xml.hpp"
#include "Compression.hpp"
#include "Archive.hpp"
#include "installer/Platform.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <sstream>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace zplus::runtime {

using Opcode = zplus::ir::Opcode;


struct RuntimeArray;
struct RuntimeString;
struct RuntimeStruct;
struct RuntimeFunction;
struct RuntimeClosure;
struct RuntimePointer {
    std::uintptr_t address = 0;
    // Nonzero only when this value still carries provenance from `&slot`.
    // The address must remain exactly at that slot to be dereferenceable.
    std::uintptr_t slotAddress = 0;
    std::uintptr_t aggregateBase = 0;
    std::size_t aggregateSize = 0;
};
struct RuntimeNativeAggregateStorage {
    std::vector<std::uint8_t> bytes;
};
using RuntimeArrayPtr = RuntimeArray*;
using RuntimeStringPtr = RuntimeString*;
using RuntimeStructPtr = RuntimeStruct*;
using RuntimeFunctionPtr = RuntimeFunction*;
using RuntimeClosurePtr = RuntimeClosure*;
struct FixedInteger {
    std::uint64_t bits = 0;
    zplus::semantic::TypeKind type = zplus::semantic::TypeKind::U64;
};
using RuntimeValue =
    std::variant<double, std::int64_t, FixedInteger, RuntimePointer,
                 std::string, bool,
                 RuntimeArrayPtr, RuntimeStringPtr,
                 RuntimeStructPtr, RuntimeFunctionPtr, RuntimeClosurePtr,
                 RuntimeNativeAggregateStorage, std::monostate>;

struct RuntimeArray {
    std::vector<RuntimeValue> elements;
    bool marked = false;
    std::size_t managedBytes = 0;
};

struct RuntimeString {
    std::string value;
    bool marked = false;
    std::size_t managedBytes = 0;
};

struct RuntimeStruct {
    std::string typeName;
    std::unordered_map<std::string, RuntimeValue> fields;
    bool marked = false;
    std::size_t managedBytes = 0;
};

struct RuntimeFunction {
    std::string name;
    bool marked = false;
    std::size_t managedBytes = 0;
};

struct RuntimeClosure {
    std::string functionName;
    std::vector<RuntimeValue> captures;
    bool marked = false;
    std::size_t managedBytes = 0;
};

static zplus::graphics::Application& graphicsApplication() {
    static zplus::graphics::Application application;
    return application;
}

static std::unordered_map<int, zplus::graphics::Event>& graphicsEvents() {
    static std::unordered_map<int, zplus::graphics::Event> events;
    return events;
}

static std::unordered_map<int, std::unique_ptr<zplus::graphics::Framebuffer>>&
graphicsFramebuffers() {
    static std::unordered_map<int, std::unique_ptr<zplus::graphics::Framebuffer>> frames;
    return frames;
}

static int& nextGraphicsFramebufferHandle() {
    static int next = 1;
    return next;
}


struct ExecutionResult {

    int status = 0;

    bool returned = false;

    RuntimeValue value = 0.0;
};


struct Environment : std::unordered_map<std::string, RuntimeValue> {
    static constexpr std::size_t inlineSlotCount = 16;

    Environment* parent = nullptr;
    Environment* globals = nullptr;
    std::array<RuntimeValue, inlineSlotCount> inlineSlots{};
    std::vector<RuntimeValue> overflowSlots;
    std::vector<RuntimeValue> deferredRoots;
    std::size_t slotCount = 0;

    void prepareSlots(std::size_t count) {
        slotCount = count;
        if (count > inlineSlots.size()) {
            overflowSlots.resize(count - inlineSlots.size());
        }
    }

    RuntimeValue& slot(std::size_t index) {
        if (index >= slotCount) {
            throw std::runtime_error("invalid runtime slot");
        }
        return index < inlineSlots.size()
            ? inlineSlots[index]
            : overflowSlots[index - inlineSlots.size()];
    }

    const RuntimeValue& slot(std::size_t index) const {
        if (index >= slotCount) {
            throw std::runtime_error("invalid runtime slot");
        }
        return index < inlineSlots.size()
            ? inlineSlots[index]
            : overflowSlots[index - inlineSlots.size()];
    }
};

class RuntimePointerTable {
public:
    std::uintptr_t allocateRaw(std::size_t size, std::size_t alignment) {
        if (size == 0) return 0;
        if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
            throw std::invalid_argument("raw allocation alignment must be a positive power of two");
        }
        if (size > std::vector<std::uint8_t>().max_size()) {
            throw std::bad_alloc();
        }
        const std::uintptr_t mask = static_cast<std::uintptr_t>(alignment - 1);
        if (nextRawAddress_ > std::numeric_limits<std::uintptr_t>::max() - mask) {
            throw std::bad_alloc();
        }
        const std::uintptr_t base = (nextRawAddress_ + mask) & ~mask;
        if (base > std::numeric_limits<std::uintptr_t>::max() - 0x10000 ||
            size > std::numeric_limits<std::uintptr_t>::max() - base - 0x10000) {
            throw std::bad_alloc();
        }
        RawAllocation allocation;
        allocation.bytes.resize(size);
        allocation.extent = size;
        allocation.alignment = alignment;
        allocations_.emplace(base, std::move(allocation));
        nextRawAddress_ = base + size + 0x10000;
        return base;
    }

    void freeRaw(std::uintptr_t address) {
        if (address == 0) return;
        const auto found = allocations_.find(address);
        if (found == allocations_.end() || !found->second.live) {
            throw std::runtime_error("invalid or already freed raw allocation pointer");
        }
        found->second.live = false;
        found->second.bytes.clear();
        found->second.bytes.shrink_to_fit();
    }

    std::uintptr_t reallocateRaw(std::uintptr_t address, std::size_t size) {
        if (address == 0) return allocateRaw(size, alignof(std::max_align_t));
        if (size == 0) {
            freeRaw(address);
            return 0;
        }
        const auto found = allocations_.find(address);
        if (found == allocations_.end() || !found->second.live) {
            throw std::runtime_error("reallocation requires a live allocation base pointer");
        }
        const std::size_t copySize = std::min(size, found->second.bytes.size());
        const std::size_t alignment = found->second.alignment;
        const std::uintptr_t replacement = allocateRaw(size, alignment);
        auto& next = allocations_.at(replacement).bytes;
        std::copy_n(found->second.bytes.begin(), copySize, next.begin());
        freeRaw(address);
        return replacement;
    }

    bool containsRaw(std::uintptr_t address, std::size_t count) const {
        if (address == 0) return count == 0;
        auto found = allocations_.upper_bound(address);
        if (found == allocations_.begin()) return false;
        --found;
        if (!found->second.live || address < found->first) return false;
        const std::uintptr_t offset = address - found->first;
        return offset <= found->second.extent &&
            count <= found->second.extent - static_cast<std::size_t>(offset);
    }

    bool isRawAddress(std::uintptr_t address) const {
        auto found = allocations_.upper_bound(address);
        if (found == allocations_.begin()) return false;
        --found;
        // Keep the interpreter's reserved gap associated with its allocation
        // so near out-of-bounds accesses reach rawBytes() and get a raw-memory
        // diagnostic instead of falling through to synthetic slot pointers.
        return address >= found->first &&
            address - found->first < found->second.extent + 0x10000;
    }

    std::vector<std::uint8_t>& rawBytes(std::uintptr_t address,
                                        std::size_t count) {
        auto found = allocations_.upper_bound(address);
        if (found == allocations_.begin()) {
            throw std::runtime_error("raw memory operation uses an invalid pointer");
        }
        --found;
        if (!found->second.live || address < found->first) {
            throw std::runtime_error("raw memory operation uses a freed pointer");
        }
        const std::uintptr_t offset = address - found->first;
        if (offset > found->second.bytes.size() ||
            count > found->second.bytes.size() - static_cast<std::size_t>(offset)) {
            throw std::out_of_range(
                "raw allocation memory access is out of bounds");
        }
        found->second.lastOffset = static_cast<std::size_t>(offset);
        return found->second.bytes;
    }

    std::size_t rawOffset(std::uintptr_t address, std::size_t count) {
        (void)rawBytes(address, count);
        auto found = allocations_.upper_bound(address);
        --found;
        return found->second.lastOffset;
    }

    std::uintptr_t addressOf(Environment& owner, RuntimeValue& value) {
        if (const auto found = valueAddresses_.find(&value);
            found != valueAddresses_.end()) {
            return found->second;
        }
        constexpr std::uintptr_t tokenStride = 0x10000;
        if (nextAddress_ >
            std::numeric_limits<std::uintptr_t>::max() - tokenStride) {
            throw std::overflow_error(
                "interpreter pointer token space is exhausted");
        }
        const std::uintptr_t address = nextAddress_;
        nextAddress_ += tokenStride;
        addresses_.emplace(address, &value);
        valueAddresses_.emplace(&value, address);
        owners_[&owner].push_back(address);
        return address;
    }

    RuntimeValue& resolve(std::uintptr_t address) const {
        const auto found = addresses_.find(address);
        if (found == addresses_.end() || !found->second) {
            throw std::runtime_error(
                "interpreter cannot dereference a pointer outside a live "
                "runtime value slot");
        }
        return *found->second;
    }

    RuntimeValue& resolveAddress(std::uintptr_t address) const {
        return resolve(address);
    }

    std::pair<RuntimeValue&, std::size_t> resolveAddressWithin(
        std::uintptr_t address
    ) const {
        constexpr std::uintptr_t tokenStride = 0x10000;
        auto found = addresses_.upper_bound(address);
        if (found == addresses_.begin()) {
            throw std::runtime_error(
                "interpreter memory operation uses an address outside a live value slot");
        }
        --found;
        const std::uintptr_t offset = address - found->first;
        if (offset >= tokenStride || !found->second) {
            throw std::runtime_error(
                "interpreter memory operation uses an address outside a live value slot");
        }
        return {*found->second, static_cast<std::size_t>(offset)};
    }

    void invalidate(Environment& owner) noexcept {
        const auto found = owners_.find(&owner);
        if (found == owners_.end()) return;
        for (const std::uintptr_t address : found->second) {
            const auto slot = addresses_.find(address);
            if (slot != addresses_.end()) {
                valueAddresses_.erase(slot->second);
                addresses_.erase(slot);
            }
        }
        owners_.erase(found);
    }

    void reset() noexcept {
        addresses_.clear();
        valueAddresses_.clear();
        owners_.clear();
        nextAddress_ = 0x10000;
        allocations_.clear();
        nextRawAddress_ = static_cast<std::uintptr_t>(0x700000000000ULL);
    }

private:
    struct RawAllocation {
        std::vector<std::uint8_t> bytes;
        std::size_t extent = 0;
        std::size_t alignment = alignof(std::max_align_t);
        bool live = true;
        std::size_t lastOffset = 0;
    };
    std::uintptr_t nextAddress_ = 0x10000;
    std::uintptr_t nextRawAddress_ = static_cast<std::uintptr_t>(0x700000000000ULL);
    std::map<std::uintptr_t, RuntimeValue*> addresses_;
    std::unordered_map<RuntimeValue*, std::uintptr_t> valueAddresses_;
    std::unordered_map<Environment*, std::vector<std::uintptr_t>> owners_;
    std::map<std::uintptr_t, RawAllocation> allocations_;
};

thread_local RuntimePointerTable runtimePointerTable;

class RuntimePointerLifetimeScope {
public:
    explicit RuntimePointerLifetimeScope(Environment& environment)
        : environment_(environment) {}

    ~RuntimePointerLifetimeScope() {
        runtimePointerTable.invalidate(environment_);
    }

    RuntimePointerLifetimeScope(const RuntimePointerLifetimeScope&) = delete;
    RuntimePointerLifetimeScope& operator=(
        const RuntimePointerLifetimeScope&) = delete;

private:
    Environment& environment_;
};

thread_local std::vector<Environment*> activeRuntimeEnvironments;

class EnvironmentRootScope {
public:
    explicit EnvironmentRootScope(Environment& environment) {
        activeRuntimeEnvironments.push_back(&environment);
    }

    ~EnvironmentRootScope() {
        if (!activeRuntimeEnvironments.empty()) {
            activeRuntimeEnvironments.pop_back();
        }
    }

    EnvironmentRootScope(const EnvironmentRootScope&) = delete;
    EnvironmentRootScope& operator=(const EnvironmentRootScope&) = delete;
};

class ManagedHeap {
public:
    static constexpr std::size_t initialThreshold = 64 * 1024;
    static constexpr std::size_t minimumThreshold = 1024;
    static constexpr std::size_t maximumThreshold = 1ULL << 40;

    RuntimeArrayPtr makeArray(std::vector<RuntimeValue> elements) {
        collectIfNeeded(std::span<const RuntimeValue>(elements));
        auto object = std::make_unique<RuntimeArray>();
        object->elements = std::move(elements);
        object->managedBytes = checkedArrayBytes(object->elements.capacity());
        if (object->managedBytes >
            std::numeric_limits<std::size_t>::max() - bytesUsed_) {
            throw std::overflow_error("managed heap byte count overflow");
        }
        RuntimeArrayPtr result = object.get();
        const std::size_t allocatedBytes = object->managedBytes;
        arrays_.push_back(std::move(object));
        bytesUsed_ += allocatedBytes;
        return result;
    }

    RuntimeFunctionPtr makeFunction(std::string name) {
        collectIfNeeded();
        auto object = std::make_unique<RuntimeFunction>();
        object->name = std::move(name);
        std::size_t allocatedBytes = sizeof(RuntimeFunction) + object->name.capacity();
        if (allocatedBytes > std::numeric_limits<std::size_t>::max() - bytesUsed_) {
            throw std::overflow_error("managed heap function size overflow");
        }
        object->managedBytes = allocatedBytes;
        RuntimeFunctionPtr result = object.get();
        functions_.push_back(std::move(object));
        bytesUsed_ += allocatedBytes;
        return result;
    }

    RuntimeClosurePtr makeClosure(
        std::string functionName,
        std::span<const RuntimeValue> captures
    ) {
        collectIfNeeded(captures);
        auto object = std::make_unique<RuntimeClosure>();
        object->functionName = std::move(functionName);
        object->captures.assign(captures.begin(), captures.end());
        std::size_t allocatedBytes = sizeof(RuntimeClosure);
        addManagedBytes(allocatedBytes, object->functionName.capacity());
        addManagedBytes(
            allocatedBytes,
            checkedMultiply(object->captures.capacity(), sizeof(RuntimeValue)));
        if (allocatedBytes > std::numeric_limits<std::size_t>::max() - bytesUsed_) {
            throw std::overflow_error("managed heap closure size overflow");
        }
        object->managedBytes = allocatedBytes;
        RuntimeClosurePtr result = object.get();
        closures_.push_back(std::move(object));
        bytesUsed_ += allocatedBytes;
        return result;
    }

    void push(RuntimeArray& array, RuntimeValue value) {
        std::array<RuntimeValue, 2> roots{RuntimeArrayPtr{&array}, value};
        ensureCapacity(array, checkedRequiredSize(array, 1), roots);
        array.elements.push_back(std::move(value));
    }

    RuntimeValue pop(RuntimeArray& array) {
        if (array.elements.empty()) {
            throw std::out_of_range("cannot pop from an empty array");
        }
        RuntimeValue value = std::move(array.elements.back());
        array.elements.pop_back();
        return value;
    }

    void clear(RuntimeArray& array) noexcept {
        array.elements.clear();
    }

    void insert(RuntimeArray& array, std::size_t index, RuntimeValue value) {
        if (index > array.elements.size()) {
            throw std::out_of_range(
                "array insertion index " + std::to_string(index) +
                " is out of bounds for array of length " +
                std::to_string(array.elements.size()));
        }
        std::array<RuntimeValue, 2> roots{RuntimeArrayPtr{&array}, value};
        ensureCapacity(array, checkedRequiredSize(array, 1), roots);
        array.elements.insert(
            array.elements.begin() + static_cast<std::ptrdiff_t>(index),
            std::move(value));
    }

    RuntimeValue remove(RuntimeArray& array, std::size_t index) {
        if (index >= array.elements.size()) {
            throw std::out_of_range(
                "array index " + std::to_string(index) +
                " is out of bounds for array of length " +
                std::to_string(array.elements.size()));
        }
        auto element = array.elements.begin() + static_cast<std::ptrdiff_t>(index);
        RuntimeValue value = std::move(*element);
        array.elements.erase(element);
        return value;
    }

    RuntimeStringPtr makeString(
        std::string value,
        std::span<const RuntimeValue> temporaryRoots = {}
    ) {
        collectIfNeeded(temporaryRoots);
        auto object = std::make_unique<RuntimeString>();
        object->value = std::move(value);
        object->managedBytes = checkedAdd(
            sizeof(RuntimeString), object->value.capacity());
        if (object->managedBytes >
            std::numeric_limits<std::size_t>::max() - bytesUsed_) {
            throw std::overflow_error("managed heap byte count overflow");
        }
        RuntimeStringPtr result = object.get();
        const std::size_t allocatedBytes = object->managedBytes;
        strings_.push_back(std::move(object));
        bytesUsed_ += allocatedBytes;
        return result;
    }

    RuntimeStructPtr makeStruct(
        std::string typeName,
        std::unordered_map<std::string, RuntimeValue> fields,
        std::span<const RuntimeValue> temporaryRoots = {}
    ) {
        collectIfNeeded(temporaryRoots);
        auto object = std::make_unique<RuntimeStruct>();
        object->typeName = std::move(typeName);
        object->fields = std::move(fields);
        std::size_t allocatedBytes = sizeof(RuntimeStruct);
        addManagedBytes(allocatedBytes, object->typeName.capacity());
        addManagedBytes(
            allocatedBytes,
            checkedMultiply(object->fields.bucket_count(), sizeof(void*)));
        for (const auto& [name, _] : object->fields) {
            addManagedBytes(
                allocatedBytes,
                sizeof(std::pair<const std::string, RuntimeValue>));
            addManagedBytes(allocatedBytes, name.capacity());
        }
        if (allocatedBytes > std::numeric_limits<std::size_t>::max() - bytesUsed_) {
            throw std::overflow_error("managed heap byte count overflow");
        }
        object->managedBytes = allocatedBytes;
        RuntimeStructPtr result = object.get();
        structs_.push_back(std::move(object));
        bytesUsed_ += allocatedBytes;
        return result;
    }

    std::size_t collect(std::span<const RuntimeValue> temporaryRoots = {}) {
        std::vector<RuntimeArrayPtr> pendingArrays;
        std::vector<RuntimeStructPtr> pendingStructs;
        std::vector<RuntimeClosurePtr> pendingClosures;

        const auto markValue = [&](const RuntimeValue& value) {
            if (const auto* array = std::get_if<RuntimeArrayPtr>(&value);
                array && *array && !(*array)->marked) {
                (*array)->marked = true;
                pendingArrays.push_back(*array);
            } else if (const auto* string = std::get_if<RuntimeStringPtr>(&value);
                       string && *string && !(*string)->marked) {
                (*string)->marked = true;
            } else if (const auto* structure =
                           std::get_if<RuntimeStructPtr>(&value);
                       structure && *structure && !(*structure)->marked) {
                (*structure)->marked = true;
                pendingStructs.push_back(*structure);
            } else if (const auto* closure =
                           std::get_if<RuntimeClosurePtr>(&value);
                       closure && *closure && !(*closure)->marked) {
                (*closure)->marked = true;
                pendingClosures.push_back(*closure);
            } else if (const auto* function =
                           std::get_if<RuntimeFunctionPtr>(&value);
                       function && *function && !(*function)->marked) {
                (*function)->marked = true;
            }
        };

        const auto resetMarks = [this]() noexcept {
            for (const auto& object : arrays_) object->marked = false;
            for (const auto& object : strings_) object->marked = false;
            for (const auto& object : structs_) object->marked = false;
            for (const auto& object : closures_) object->marked = false;
            for (const auto& object : functions_) object->marked = false;
        };
        try {
            for (const Environment* environment : activeRuntimeEnvironments) {
                for (const auto& [_, value] : *environment) {
                    markValue(value);
                }
                for (std::size_t i = 0; i < environment->slotCount; ++i) {
                    markValue(environment->slot(i));
                }
                for (const RuntimeValue& value : environment->deferredRoots) {
                    markValue(value);
                }
            }
            for (const RuntimeValue& value : temporaryRoots) {
                markValue(value);
            }

            while (!pendingArrays.empty() || !pendingStructs.empty() ||
                   !pendingClosures.empty()) {
                if (!pendingArrays.empty()) {
                    RuntimeArrayPtr array = pendingArrays.back();
                    pendingArrays.pop_back();
                    for (const RuntimeValue& value : array->elements) {
                        markValue(value);
                    }
                } else if (!pendingStructs.empty()) {
                    RuntimeStructPtr structure = pendingStructs.back();
                    pendingStructs.pop_back();
                    for (const auto& [_, value] : structure->fields) {
                        markValue(value);
                    }
                } else {
                    RuntimeClosurePtr closure = pendingClosures.back();
                    pendingClosures.pop_back();
                    for (const RuntimeValue& value : closure->captures) {
                        markValue(value);
                    }
                }
            }
        } catch (...) {
            resetMarks();
            throw;
        }
        std::size_t reclaimed = 0;
        auto sweep = [this, &reclaimed](auto& objects) {
            auto current = objects.begin();
            while (current != objects.end()) {
                if (!(*current)->marked) {
                    bytesUsed_ -= (*current)->managedBytes;
                    current = objects.erase(current);
                    ++reclaimed;
                } else {
                    (*current)->marked = false;
                    ++current;
                }
            }
        };
        sweep(arrays_);
        sweep(strings_);
        sweep(structs_);
        sweep(closures_);
        sweep(functions_);

        ++collectionCount_;
        const std::size_t liveGrowth =
            bytesUsed_ > (maximumThreshold / 2)
                ? maximumThreshold
                : bytesUsed_ * 2;
        nextCollectionThreshold_ =
            std::max(minimumCollectionThreshold_, liveGrowth);
        return reclaimed;
    }

    void setThreshold(std::size_t bytes) {
        minimumCollectionThreshold_ = bytes;
        nextCollectionThreshold_ = std::max(bytes, bytesUsed_);
    }

    std::size_t bytesUsed() const noexcept { return bytesUsed_; }
    std::size_t objectCount() const noexcept {
        return arrays_.size() + strings_.size() + structs_.size() +
            closures_.size() + functions_.size();
    }
    std::size_t collectionCount() const noexcept { return collectionCount_; }

private:
    static std::size_t checkedAdd(std::size_t left, std::size_t right) {
        if (right > std::numeric_limits<std::size_t>::max() - left) {
            throw std::overflow_error("managed heap object size overflow");
        }
        return left + right;
    }

    static std::size_t checkedMultiply(
        std::size_t left,
        std::size_t right
    ) {
        if (right != 0 &&
            left > std::numeric_limits<std::size_t>::max() / right) {
            throw std::overflow_error("managed heap object size overflow");
        }
        return left * right;
    }

    static void addManagedBytes(std::size_t& total, std::size_t amount) {
        if (amount > std::numeric_limits<std::size_t>::max() - total) {
            throw std::overflow_error("managed heap object size overflow");
        }
        total += amount;
    }

    static std::size_t checkedRequiredSize(
        const RuntimeArray& array,
        std::size_t additional
    ) {
        if (additional > array.elements.max_size() - array.elements.size()) {
            throw std::length_error("array capacity overflow");
        }
        return array.elements.size() + additional;
    }

    static std::size_t checkedArrayBytes(std::size_t capacity) {
        if (capacity >
            (std::numeric_limits<std::size_t>::max() - sizeof(RuntimeArray)) /
                sizeof(RuntimeValue)) {
            throw std::length_error("array capacity overflow");
        }
        return sizeof(RuntimeArray) + capacity * sizeof(RuntimeValue);
    }

    void ensureCapacity(
        RuntimeArray& array,
        std::size_t required,
        std::span<const RuntimeValue> temporaryRoots
    ) {
        if (required <= array.elements.capacity()) return;
        collectIfNeeded(temporaryRoots);
        if (required > array.elements.max_size()) {
            throw std::length_error("array capacity overflow");
        }
        const std::size_t capacity = array.elements.capacity();
        const std::size_t doubled = capacity == 0
            ? std::min<std::size_t>(4, array.elements.max_size())
            : capacity > array.elements.max_size() / 2
                ? array.elements.max_size()
                : capacity * 2;
        const std::size_t newCapacity = std::max(required, doubled);
        std::vector<RuntimeValue> expanded;
        expanded.reserve(newCapacity);
        const std::size_t actualCapacity = expanded.capacity();
        const std::size_t newBytes = checkedArrayBytes(actualCapacity);
        if (newBytes > array.managedBytes &&
            newBytes - array.managedBytes >
                std::numeric_limits<std::size_t>::max() - bytesUsed_) {
            throw std::overflow_error("managed heap byte count overflow");
        }
        static_assert(std::is_nothrow_move_constructible_v<RuntimeValue>);
        for (RuntimeValue& value : array.elements) {
            expanded.push_back(std::move(value));
        }
        array.elements.swap(expanded);
        bytesUsed_ += newBytes - array.managedBytes;
        array.managedBytes = newBytes;
    }

    void collectIfNeeded(std::span<const RuntimeValue> temporaryRoots = {}) {
        if (bytesUsed_ >= nextCollectionThreshold_) {
            collect(temporaryRoots);
        }
    }

    std::vector<std::unique_ptr<RuntimeArray>> arrays_;
    std::vector<std::unique_ptr<RuntimeString>> strings_;
    std::vector<std::unique_ptr<RuntimeStruct>> structs_;
    std::vector<std::unique_ptr<RuntimeClosure>> closures_;
    std::vector<std::unique_ptr<RuntimeFunction>> functions_;
    std::size_t bytesUsed_ = 0;
    std::size_t collectionCount_ = 0;
    std::size_t minimumCollectionThreshold_ = initialThreshold;
    std::size_t nextCollectionThreshold_ = initialThreshold;
};

thread_local ManagedHeap* activeManagedHeap = nullptr;

static ManagedHeap& managedHeap() {
    if (!activeManagedHeap) {
        throw std::runtime_error("managed heap is unavailable");
    }
    return *activeManagedHeap;
}

class ManagedHeapScope {
public:
    explicit ManagedHeapScope(ManagedHeap& heap) : previous_(activeManagedHeap) {
        activeManagedHeap = &heap;
    }

    ~ManagedHeapScope() { activeManagedHeap = previous_; }

    ManagedHeapScope(const ManagedHeapScope&) = delete;
    ManagedHeapScope& operator=(const ManagedHeapScope&) = delete;

private:
    ManagedHeap* previous_;
};

thread_local zplus::ast::Location activeRuntimeLocation;
thread_local std::vector<const zplus::ir::Function*> runtimeFrames;

class RuntimeFrameScope {
public:
    explicit RuntimeFrameScope(const zplus::ir::Function& function)
        : uncaughtExceptions_(std::uncaught_exceptions()) {
        runtimeFrames.push_back(&function);
    }

    ~RuntimeFrameScope() {
        if (std::uncaught_exceptions() == uncaughtExceptions_ &&
            !runtimeFrames.empty()) {
            runtimeFrames.pop_back();
        }
    }

private:
    int uncaughtExceptions_;
};

class RuntimeContextScope {
public:
    ~RuntimeContextScope() {
        runtimeFrames.clear();
        activeRuntimeEnvironments.clear();
        activeRuntimeLocation = {};
    }
};

static bool isNumber(
    const RuntimeValue& value
) noexcept {

    return std::holds_alternative<double>(
        value
    );
}

static bool isInteger(const RuntimeValue& value) noexcept {
    return std::holds_alternative<std::int64_t>(value) ||
        std::holds_alternative<FixedInteger>(value);
}

static std::uint64_t integerMask(zplus::semantic::TypeKind type) {
    const unsigned width = zplus::semantic::integerWidthBits(type);
    return width == 64 ? std::numeric_limits<std::uint64_t>::max()
                       : (std::uint64_t{1} << width) - 1;
}

static std::uint64_t integerBits(const RuntimeValue& value) {
    if (const auto* integer = std::get_if<FixedInteger>(&value)) {
        return integer->bits;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return std::bit_cast<std::uint64_t>(*integer);
    }
    throw std::runtime_error("runtime value is not an integer");
}

static std::int64_t signedInteger(const RuntimeValue& value) {
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return *integer;
    }
    const auto* fixed = std::get_if<FixedInteger>(&value);
    if (!fixed || !zplus::semantic::isSignedIntegerType(fixed->type)) {
        throw std::runtime_error("runtime value is not a signed integer");
    }
    const unsigned width = zplus::semantic::integerWidthBits(fixed->type);
    const std::uint64_t bits = fixed->bits & integerMask(fixed->type);
    if (width == 64) return std::bit_cast<std::int64_t>(bits);
    const std::uint64_t sign = std::uint64_t{1} << (width - 1);
    return static_cast<std::int64_t>((bits ^ sign) - sign);
}

static RuntimeValue makeFixedInteger(
    std::uint64_t bits,
    zplus::semantic::TypeKind type
) {
    return FixedInteger{bits & integerMask(type), type};
}

static zplus::semantic::Type runtimeIntegerType(
    const RuntimeValue& value,
    const zplus::semantic::Type& fallback = zplus::semantic::Type::unknown()
) {
    if (const auto* fixed = std::get_if<FixedInteger>(&value)) {
        return zplus::semantic::Type(fixed->type);
    }
    if (std::holds_alternative<std::int64_t>(value)) {
        return zplus::semantic::Type::intType();
    }
    return fallback;
}


static bool isString(
    const RuntimeValue& value
) noexcept {

    if (std::holds_alternative<std::string>(value)) {
        return true;
    }
    const auto* string = std::get_if<RuntimeStringPtr>(&value);
    return string && *string;
}

static const std::string& stringValue(const RuntimeValue& value) {
    if (const auto* string = std::get_if<std::string>(&value)) {
        return *string;
    }
    if (const auto* string = std::get_if<RuntimeStringPtr>(&value);
        string && *string) {
        return (*string)->value;
    }
    throw std::runtime_error("runtime value is not a string");
}

static bool isBoolean(
    const RuntimeValue& value
) noexcept {

    return std::holds_alternative<bool>(
        value
    );
}

static bool isArray(const RuntimeValue& value) noexcept {
    const auto* array = std::get_if<RuntimeArrayPtr>(&value);
    return array && *array;
}

static bool isStruct(const RuntimeValue& value) noexcept {
    const auto* structure = std::get_if<RuntimeStructPtr>(&value);
    return structure && *structure;
}

static bool isNull(const RuntimeValue& value) noexcept {
    return std::holds_alternative<std::monostate>(value);
}

static bool isFunction(const RuntimeValue& value) noexcept {
    const auto* function = std::get_if<RuntimeFunctionPtr>(&value);
    return function && *function;
}

static bool isClosure(const RuntimeValue& value) noexcept {
    const auto* closure = std::get_if<RuntimeClosurePtr>(&value);
    return closure && *closure;
}

static std::size_t checkedArrayIndex(
    const RuntimeValue& value,
    const RuntimeArray& array
) {
    if (isInteger(value)) {
        std::uint64_t index = 0;
        if (std::holds_alternative<std::int64_t>(value) ||
            zplus::semantic::isSignedIntegerType(
                std::get<FixedInteger>(value).type)) {
            const std::int64_t signedIndex = signedInteger(value);
            if (signedIndex < 0) {
                throw std::out_of_range(
                    "integer array index is outside the array bounds");
            }
            index = static_cast<std::uint64_t>(signedIndex);
        } else {
            index = integerBits(value);
        }
        if (index >= array.elements.size()) {
            throw std::out_of_range(
                "integer array index is outside the array bounds");
        }
        return static_cast<std::size_t>(index);
    }
    if (!isNumber(value)) {
        throw std::runtime_error("array index must be a number");
    }

    const double index = std::get<double>(value);
    if (!std::isfinite(index) || std::floor(index) != index || index < 0.0) {
        throw std::out_of_range("array index must be a non-negative integer");
    }
    if (index >= static_cast<double>(array.elements.size())) {
        throw std::out_of_range(
            "array index " + std::to_string(index) +
            " is out of bounds for array of length " +
            std::to_string(array.elements.size())
        );
    }
    return static_cast<std::size_t>(index);
}


static double toNumber(
    const RuntimeValue& value
) {

    if (isNull(value)) {
        throw std::invalid_argument("null cannot be converted to a number");
    }

    if (isNumber(value)) {
        return std::get<double>(value);
    }
    if (isInteger(value)) {
        if (std::holds_alternative<FixedInteger>(value)) {
            const auto& fixed = std::get<FixedInteger>(value);
            return zplus::semantic::isSignedIntegerType(fixed.type)
                ? static_cast<double>(signedInteger(value))
                : static_cast<double>(integerBits(value));
        }
        return static_cast<double>(std::get<std::int64_t>(value));
    }

    if (isBoolean(value)) {

        return std::get<bool>(value)
            ? 1.0
            : 0.0;
    }

    if (isString(value)) {

        const std::string& text = stringValue(value);

        try {

            std::size_t consumed = 0;

            const double number =
                std::stod(
                    text,
                    &consumed
                );

            if (consumed == text.size()) {
                return number;
            }
        }
        catch (...) {
        }
    }

    return 0.0;
}

static std::int64_t toBitwiseInteger(const RuntimeValue& value) {
    if (isInteger(value)) return signedInteger(value);
    const double number = toNumber(value);
    constexpr double minimum =
        static_cast<double>(std::numeric_limits<std::int64_t>::min());
    constexpr double limit = -minimum;
    if (!std::isfinite(number) || number < minimum || number >= limit) {
        return std::numeric_limits<std::int64_t>::min();
    }
    return static_cast<std::int64_t>(number);
}

static std::int64_t applyBitwise(
    Opcode opcode,
    std::int64_t left,
    std::int64_t right
) {
    if (opcode == Opcode::BitAnd || opcode == Opcode::AndAssign) return left & right;
    if (opcode == Opcode::BitOr || opcode == Opcode::OrAssign) return left | right;
    if (opcode == Opcode::BitXor || opcode == Opcode::XorAssign) return left ^ right;

    const unsigned shift =
        static_cast<unsigned>(static_cast<std::uint64_t>(right) & 63U);
    if (opcode == Opcode::ShiftLeft || opcode == Opcode::ShiftLeftAssign) {
        const std::uint64_t bits = std::bit_cast<std::uint64_t>(left) << shift;
        return std::bit_cast<std::int64_t>(bits);
    }
    return left >> shift;
}


static bool toBool(
    const RuntimeValue& value
) {

    if (isBoolean(value)) {
        return std::get<bool>(value);
    }

    if (isNumber(value)) {
        return std::get<double>(value) != 0.0;
    }
    if (isInteger(value)) {
        return integerBits(value) != 0;
    }

    if (isString(value)) {
        return !stringValue(value).empty();
    }
    if (isArray(value)) {
        return true;
    }

    return false;
}


static std::string valueToString(
    const RuntimeValue& value
) {

    if (isString(value)) {
        return stringValue(value);
    }

    if (isBoolean(value)) {

        return std::get<bool>(value)
            ? "true"
            : "false";
    }

    if (isNumber(value)) {
        return zplus::runtime::formatNumber(std::get<double>(value));
    }
    if (isInteger(value)) {
        if (const auto* fixed = std::get_if<FixedInteger>(&value)) {
            if (zplus::semantic::isSignedIntegerType(fixed->type)) {
                return std::to_string(signedInteger(value));
            }
            return std::to_string(integerBits(value));
        }
        return std::to_string(std::get<std::int64_t>(value));
    }
    if (const auto* pointer = std::get_if<RuntimePointer>(&value)) {
        std::ostringstream result;
        result << "0x" << std::hex << pointer->address;
        return result.str();
    }

    if (isArray(value)) {
        const auto& elements = std::get<RuntimeArrayPtr>(value)->elements;
        std::string result = "[";
        for (std::size_t i = 0; i < elements.size(); ++i) {
            if (i != 0) result += ", ";
            result += valueToString(elements[i]);
        }
        result += "]";
        return result;
    }
    if (isStruct(value)) {
        return std::get<RuntimeStructPtr>(value)->typeName;
    }
    if (isNull(value)) {
        return "null";
    }
    if (isFunction(value)) {
        return "<function:" + std::get<RuntimeFunctionPtr>(value)->name + ">";
    }
    if (isClosure(value)) {
        return "<closure:" + std::get<RuntimeClosurePtr>(value)->functionName + ">";
    }

    return "";
}


void initialize() {

#ifdef _WIN32

    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

#endif
}


static std::string unquote(
    const std::string& value
) {

    if (value.size() >= 2) {

        const char first =
            value.front();

        const char last =
            value.back();

        if (
            (
                first == '"' &&
                last == '"'
            ) ||
            (
                first == '\'' &&
                last == '\''
            )
        ) {

            return value.substr(
                1,
                value.size() - 2
            );
        }
    }

    return value;
}


static RuntimeValue resolveValue(
    const zplus::ir::Value& operand,
    const Environment& environment
) {

    const std::string& name =
        operand.name;

    if (operand.runtimeSlot != zplus::ir::kInvalidRuntimeSlot) {
        const Environment* storage = operand.globalSlot
            ? environment.globals
            : &environment;
        if (storage) {
            return storage->slot(operand.runtimeSlot);
        }
    }

    if (operand.hasNumericValue) {
        if (operand.type.kind == zplus::semantic::TypeKind::Int) {
            std::string_view digits(name);
            const bool negative =
                !digits.empty() && digits.front() == '-';
            if (negative) digits.remove_prefix(1);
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
            const std::uint64_t maxMagnitude =
                negative
                    ? (std::uint64_t{1} << 63)
                    : static_cast<std::uint64_t>(
                          std::numeric_limits<std::int64_t>::max());
            if (parsed.ec != std::errc{} ||
                parsed.ptr != digits.data() + digits.size() ||
                magnitude > maxMagnitude) {
                throw std::runtime_error(
                    "invalid signed 64-bit integer literal '" + name + "'");
            }
            const std::uint64_t bits =
                negative ? std::uint64_t{0} - magnitude : magnitude;
            return std::bit_cast<std::int64_t>(bits);
        }
        if (zplus::semantic::isIntegerType(operand.type.kind)) {
            int base = 10;
            const char* begin = name.data();
            const char* end = begin + name.size();
            bool negative = begin != end && *begin == '-';
            const char* digits = begin + (negative ? 1 : 0);
            if (end - digits > 2 && digits[0] == '0' &&
                (digits[1] == 'x' || digits[1] == 'X' ||
                 digits[1] == 'b' || digits[1] == 'B')) {
                base = (digits[1] == 'b' || digits[1] == 'B') ? 2 : 16;
                digits += 2;
            }
            if (zplus::semantic::isSignedIntegerType(operand.type.kind)) {
                std::int64_t integer = 0;
                const auto parsed =
                    base == 10
                        ? std::from_chars(begin, end, integer, 10)
                        : std::from_chars(digits, end, integer, base);
                if (parsed.ec != std::errc{} || parsed.ptr != end) {
                    throw std::runtime_error(
                        "invalid signed integer literal '" + name + "'");
                }
                return makeFixedInteger(
                    std::bit_cast<std::uint64_t>(integer),
                    operand.type.kind);
            }
            std::uint64_t integer = 0;
            const auto parsed =
                std::from_chars(digits, end, integer, base);
            if (parsed.ec != std::errc{} || parsed.ptr != end) {
                throw std::runtime_error(
                    "invalid unsigned integer literal '" + name + "'");
            }
            return makeFixedInteger(integer, operand.type.kind);
        }
        return operand.numericValue;
    }

    if (operand.kind == zplus::ir::Value::Kind::Boolean) {
        return name == "true" || name == "True";
    }

    if (operand.kind == zplus::ir::Value::Kind::Null) {
        return std::monostate{};
    }

    if (operand.kind == zplus::ir::Value::Kind::String ||
        operand.kind == zplus::ir::Value::Kind::Character) {
        return unquote(name);
    }


    for (const Environment* scope = &environment; scope; scope = scope->parent) {
        const auto found = scope->find(name);
        if (found != scope->end()) {
            return found->second;
        }
    }


    if (
        name == "true" ||
        name == "True"
    ) {
        return true;
    }

    if (
        name == "false" ||
        name == "False"
    ) {
        return false;
    }


    if (
        name == "null" ||
        name == "Null"
    ) {
        return false;
    }


    if (
        name.size() >= 2 &&
        (
            (
                name.front() == '"' &&
                name.back() == '"'
            ) ||
            (
                name.front() == '\'' &&
                name.back() == '\''
            )
        )
    ) {

        return unquote(name);
    }


    double number = 0.0;
    if (zplus::numeric::parseLiteral(name, number)) return number;


    return name;
}


static void storeResult(
    const zplus::ir::Instruction& instruction,
    RuntimeValue value,
    Environment& environment
) {

    if (instruction.result.empty()) {
        return;
    }

    if (instruction.resultSlot != zplus::ir::kInvalidRuntimeSlot) {
        environment.slot(instruction.resultSlot) = std::move(value);
    } else {
        environment[instruction.result] = std::move(value);
    }
}

static void storeVariable(
    Environment& environment,
    const zplus::ir::Value& target,
    RuntimeValue value
) {
    if (target.runtimeSlot != zplus::ir::kInvalidRuntimeSlot) {
        Environment* storage = target.globalSlot
            ? environment.globals
            : &environment;
        if (storage) {
            storage->slot(target.runtimeSlot) = std::move(value);
            return;
        }
    }

    const std::string& name = target.name;
    for (Environment* scope = &environment; scope; scope = scope->parent) {
        const auto found = scope->find(name);
        if (found != scope->end()) {
            found->second = std::move(value);
            return;
        }
    }
    environment[name] = std::move(value);
}

struct ResolvedRuntimeStorage {
    Environment* owner = nullptr;
    RuntimeValue* value = nullptr;
};

static ResolvedRuntimeStorage resolveStorage(
    const zplus::ir::Value& target,
    Environment& environment
) {
    if (target.runtimeSlot != zplus::ir::kInvalidRuntimeSlot) {
        Environment* storage = target.globalSlot
            ? environment.globals
            : &environment;
        if (storage) {
            return {storage, &storage->slot(target.runtimeSlot)};
        }
    }

    for (Environment* scope = &environment; scope; scope = scope->parent) {
        const auto found = scope->find(target.name);
        if (found != scope->end()) return {scope, &found->second};
    }
    throw std::runtime_error(
        "cannot take the address of unavailable variable '" + target.name + "'");
}

static std::uintptr_t rawPointerAddress(const RuntimeValue& value) {
    if (isNull(value)) return 0;
    if (const auto* pointer = std::get_if<RuntimePointer>(&value)) {
        return pointer->address;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return static_cast<std::uintptr_t>(
            std::bit_cast<std::uint64_t>(*integer));
    }
    if (const auto* integer = std::get_if<FixedInteger>(&value)) {
        return static_cast<std::uintptr_t>(integer->bits);
    }
    throw std::runtime_error("runtime value is not a pointer or integer address");
}

static FixedInteger& resolveAtomicU64Slot(const RuntimeValue& value) {
    if (!std::holds_alternative<RuntimePointer>(value) &&
        !std::holds_alternative<std::int64_t>(value) &&
        !std::holds_alternative<FixedInteger>(value)) {
        throw std::runtime_error(
            "interpreter atomic address must be a pointer or usize value");
    }
    const std::uintptr_t address = rawPointerAddress(value);
    if (address == 0) {
        throw std::runtime_error("atomic operation cannot use a null address");
    }
    auto& slot = runtimePointerTable.resolveAddress(address);
    auto* integer = std::get_if<FixedInteger>(&slot);
    if (!integer || integer->type != zplus::semantic::TypeKind::U64) {
        throw std::runtime_error(
            "interpreter atomic u64 operation requires a live u64 value slot");
    }
    return *integer;
}

static std::uint32_t atomicOrderValue(
    const RuntimeValue& value, const std::string& role
) {
    const double order = toNumber(value);
    if (!std::isfinite(order) || std::trunc(order) != order ||
        order < 0 || order > 4) {
        throw std::runtime_error("atomic " + role + " memory order must be from 0 to 4");
    }
    return static_cast<std::uint32_t>(order);
}

static void validateRuntimeAtomicOrder(
    const std::string& callee, const std::vector<RuntimeValue>& arguments
) {
    constexpr std::uint32_t relaxedAcquireSequential =
        (1u << 0) | (1u << 1) | (1u << 4);
    constexpr std::uint32_t relaxedReleaseSequential = 1u | (1u << 2) | (1u << 4);
    constexpr std::uint32_t allOrders = (1u << 5) - 1;
    if (callee == "__zp_atomic_load_u64") {
        const auto order = atomicOrderValue(arguments[1], "load");
        if ((relaxedAcquireSequential & (1u << order)) == 0) {
            throw std::runtime_error("atomic load has an invalid memory order");
        }
    } else if (callee == "__zp_atomic_store_u64") {
        const auto order = atomicOrderValue(arguments[2], "store");
        if ((relaxedReleaseSequential & (1u << order)) == 0) {
            throw std::runtime_error("atomic store has an invalid memory order");
        }
    } else if (callee == "__zp_atomic_compare_exchange_u64") {
        const auto success = atomicOrderValue(arguments[3], "success");
        const auto failure = atomicOrderValue(arguments[4], "failure");
        if ((allOrders & (1u << success)) == 0 ||
            (relaxedAcquireSequential & (1u << failure)) == 0 ||
            (failure == 1 && success != 1 && success != 3 && success != 4) ||
            (failure == 4 && success != 4)) {
            throw std::runtime_error(
                "compare-exchange failure memory order cannot be stronger than success");
        }
    } else {
        const auto order = atomicOrderValue(arguments[2], "operation");
        if ((allOrders & (1u << order)) == 0) {
            throw std::runtime_error("atomic operation has an invalid memory order");
        }
    }
}

static RuntimeValue executeAtomicBuiltin(
    const std::string& callee, const std::vector<RuntimeValue>& arguments
) {
    validateRuntimeAtomicOrder(callee, arguments);
    const auto readWord = [](const RuntimeValue& addressValue) {
        const std::uintptr_t address = rawPointerAddress(addressValue);
        if (address == 0 || address % alignof(std::uint64_t) != 0) {
            throw std::runtime_error(
                "atomic u64 operation requires a non-null eight-byte-aligned address");
        }
        if (runtimePointerTable.isRawAddress(address)) {
            auto& memory = runtimePointerTable.rawBytes(address, sizeof(std::uint64_t));
            const std::size_t offset = runtimePointerTable.rawOffset(
                address, sizeof(std::uint64_t));
            std::uint64_t bits = 0;
            for (std::size_t index = 0; index < sizeof(bits); ++index) {
                bits |= static_cast<std::uint64_t>(memory[offset + index]) <<
                    (index * 8);
            }
            return bits;
        }
        return resolveAtomicU64Slot(addressValue).bits;
    };
    const auto writeWord = [](const RuntimeValue& addressValue,
                              std::uint64_t bits) {
        const std::uintptr_t address = rawPointerAddress(addressValue);
        if (address == 0 || address % alignof(std::uint64_t) != 0) {
            throw std::runtime_error(
                "atomic u64 operation requires a non-null eight-byte-aligned address");
        }
        if (runtimePointerTable.isRawAddress(address)) {
            auto& memory = runtimePointerTable.rawBytes(address, sizeof(std::uint64_t));
            const std::size_t offset = runtimePointerTable.rawOffset(
                address, sizeof(std::uint64_t));
            for (std::size_t index = 0; index < sizeof(bits); ++index) {
                memory[offset + index] = static_cast<std::uint8_t>(
                    (bits >> (index * 8)) & 0xff);
            }
            return;
        }
        resolveAtomicU64Slot(addressValue).bits = bits;
    };
    const std::uint64_t before = readWord(arguments[0]);
    if (callee == "__zp_atomic_load_u64") {
        return FixedInteger{before, zplus::semantic::TypeKind::U64};
    }
    if (callee == "__zp_atomic_store_u64") {
        const auto* value = std::get_if<FixedInteger>(&arguments[1]);
        if (!value || value->type != zplus::semantic::TypeKind::U64) {
            throw std::runtime_error("atomic store value must have type u64");
        }
        writeWord(arguments[0], value->bits);
        return false;
    }
    if (callee == "__zp_atomic_compare_exchange_u64") {
        const std::uint64_t expected = readWord(arguments[1]);
        const auto* desired = std::get_if<FixedInteger>(&arguments[2]);
        if (!desired || desired->type != zplus::semantic::TypeKind::U64) {
            throw std::runtime_error("compare-exchange desired value must have type u64");
        }
        if (before == expected) {
            writeWord(arguments[0], desired->bits);
            return FixedInteger{1, zplus::semantic::TypeKind::U8};
        }
        writeWord(arguments[1], before);
        return FixedInteger{0, zplus::semantic::TypeKind::U8};
    }
    const auto* operand = std::get_if<FixedInteger>(&arguments[1]);
    if (!operand || operand->type != zplus::semantic::TypeKind::U64) {
        throw std::runtime_error("atomic operation value must have type u64");
    }
    std::uint64_t after = before;
    if (callee == "__zp_atomic_exchange_u64") after = operand->bits;
    else if (callee == "__zp_atomic_fetch_add_u64") after += operand->bits;
    else if (callee == "__zp_atomic_fetch_sub_u64") after -= operand->bits;
    else if (callee == "__zp_atomic_fetch_and_u64") after &= operand->bits;
    else if (callee == "__zp_atomic_fetch_or_u64") after |= operand->bits;
    else if (callee == "__zp_atomic_fetch_xor_u64") after ^= operand->bits;
    else throw std::runtime_error("unsupported atomic operation '" + callee + "'");
    writeWord(arguments[0], after);
    return FixedInteger{before, zplus::semantic::TypeKind::U64};
}

static std::pair<std::uint64_t, std::size_t> runtimeScalarBits(
    const RuntimeValue& value
) {
    if (const auto* integer = std::get_if<FixedInteger>(&value)) {
        return {integer->bits,
                zplus::semantic::integerWidthBits(integer->type) / 8};
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return {std::bit_cast<std::uint64_t>(*integer), 8};
    }
    if (const auto* number = std::get_if<double>(&value)) {
        return {std::bit_cast<std::uint64_t>(*number), 8};
    }
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return {*boolean ? 1u : 0u, 1};
    }
    if (const auto* pointer = std::get_if<RuntimePointer>(&value)) {
        return {static_cast<std::uint64_t>(pointer->address), 8};
    }
    throw std::runtime_error(
        "interpreter memory intrinsics support scalar value slots only");
}

static std::vector<std::uint8_t> readRuntimeBytes(
    std::uintptr_t address, std::size_t count
) {
    if (count == 0) return {};
    if (runtimePointerTable.isRawAddress(address)) {
        auto& allocation = runtimePointerTable.rawBytes(address, count);
        const std::size_t offset = runtimePointerTable.rawOffset(address, count);
        return std::vector<std::uint8_t>(
            allocation.begin() + static_cast<std::ptrdiff_t>(offset),
            allocation.begin() + static_cast<std::ptrdiff_t>(offset + count));
    }
    auto [slot, offset] = runtimePointerTable.resolveAddressWithin(address);
    if (const auto* aggregate =
            std::get_if<RuntimeNativeAggregateStorage>(&slot)) {
        if (offset > aggregate->bytes.size() ||
            count > aggregate->bytes.size() - offset) {
            throw std::out_of_range(
                "interpreter memory read extends past live native aggregate storage");
        }
        return std::vector<std::uint8_t>(
            aggregate->bytes.begin() + static_cast<std::ptrdiff_t>(offset),
            aggregate->bytes.begin() +
                static_cast<std::ptrdiff_t>(offset + count));
    }
    const auto [bits, size] = runtimeScalarBits(slot);
    if (offset > size || count > size - offset) {
        throw std::out_of_range(
            "interpreter memory read extends past a live scalar value slot");
    }
    std::vector<std::uint8_t> bytes(count);
    for (std::size_t index = 0; index < count; ++index) {
        bytes[index] = static_cast<std::uint8_t>(
            (bits >> ((offset + index) * 8)) & 0xff);
    }
    return bytes;
}

static void writeRuntimeBytes(
    std::uintptr_t address, std::span<const std::uint8_t> bytes
) {
    if (bytes.empty()) return;
    if (runtimePointerTable.isRawAddress(address)) {
        auto& allocation = runtimePointerTable.rawBytes(address, bytes.size());
        const std::size_t offset = runtimePointerTable.rawOffset(address, bytes.size());
        std::copy(bytes.begin(), bytes.end(),
                  allocation.begin() + static_cast<std::ptrdiff_t>(offset));
        return;
    }
    auto [slot, offset] = runtimePointerTable.resolveAddressWithin(address);
    if (auto* aggregate =
            std::get_if<RuntimeNativeAggregateStorage>(&slot)) {
        if (offset > aggregate->bytes.size() ||
            bytes.size() > aggregate->bytes.size() - offset) {
            throw std::out_of_range(
                "interpreter memory write extends past live native aggregate storage");
        }
        std::copy(bytes.begin(), bytes.end(),
                  aggregate->bytes.begin() +
                      static_cast<std::ptrdiff_t>(offset));
        return;
    }
    auto [bits, size] = runtimeScalarBits(slot);
    if (offset > size || bytes.size() > size - offset) {
        throw std::out_of_range(
            "interpreter memory write extends past a live scalar value slot");
    }
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const std::size_t shift = (offset + index) * 8;
        bits = (bits & ~(std::uint64_t{0xff} << shift)) |
            (static_cast<std::uint64_t>(bytes[index]) << shift);
    }
    if (auto* fixed = std::get_if<FixedInteger>(&slot)) {
        fixed->bits = bits & integerMask(fixed->type);
    } else if (auto* signedValue = std::get_if<std::int64_t>(&slot)) {
        *signedValue = std::bit_cast<std::int64_t>(bits);
    } else if (auto* number = std::get_if<double>(&slot)) {
        *number = std::bit_cast<double>(bits);
    } else if (auto* boolean = std::get_if<bool>(&slot)) {
        if (bits > 1) {
            throw std::runtime_error(
                "interpreter memory write would create an invalid boolean value");
        }
        *boolean = bits != 0;
    } else if (auto* pointer = std::get_if<RuntimePointer>(&slot)) {
        pointer->address = static_cast<std::uintptr_t>(bits);
        pointer->slotAddress = 0;
    }
}

static bool isNativeAggregateType(
    const zplus::ir::Module& module,
    const zplus::semantic::Type& type
) {
    if (type.kind != zplus::semantic::TypeKind::Custom) return false;
    const auto* structure = module.findStructType(type.name);
    return structure && structure->nativeLayout;
}

static std::size_t nativeAggregateSize(
    const zplus::ir::Module& module,
    const zplus::semantic::Type& type
) {
    return zplus::ir::MemoryLayoutCalculator(module).sizeOf(type);
}

static std::size_t pointerScalarWidth(const zplus::semantic::Type& type) {
    using zplus::semantic::TypeKind;
    if (zplus::semantic::isIntegerType(type.kind)) {
        return zplus::semantic::integerWidthBits(type.kind) / 8;
    }
    if (type.kind == TypeKind::Boolean) return 1;
    if (type.kind == TypeKind::Number || type.kind == TypeKind::Pointer ||
        type.kind == TypeKind::Function) return sizeof(std::uint64_t);
    return 0;
}

static RuntimeValue loadPointerValue(
    const RuntimeValue& pointerValue,
    const zplus::semantic::Type& elementType
) {
    const auto* pointer = std::get_if<RuntimePointer>(&pointerValue);
    if (pointer && pointer->aggregateBase != 0) {
        const std::size_t width = pointerScalarWidth(elementType);
        if (width == 0) {
            throw std::runtime_error(
                "interpreter native aggregate dereference requires a scalar pointee type");
        }
        if (pointer->address < pointer->aggregateBase ||
            pointer->address - pointer->aggregateBase >
                pointer->aggregateSize ||
            width > pointer->aggregateSize -
                (pointer->address - pointer->aggregateBase)) {
            throw std::runtime_error(
                "interpreter pointer access is outside live native aggregate storage");
        }
        const auto bytes = readRuntimeBytes(pointer->address, width);
        std::uint64_t bits = 0;
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            bits |= static_cast<std::uint64_t>(bytes[index]) << (index * 8);
        }
        if (elementType.kind == zplus::semantic::TypeKind::Number) {
            return std::bit_cast<double>(bits);
        }
        if (elementType.kind == zplus::semantic::TypeKind::Pointer) {
            return RuntimePointer{static_cast<std::uintptr_t>(bits), 0};
        }
        if (elementType.kind == zplus::semantic::TypeKind::Boolean) {
            if (bits > 1) {
                throw std::runtime_error(
                    "native aggregate memory contains an invalid boolean value");
            }
            return bits != 0;
        }
        return makeFixedInteger(bits, elementType.kind);
    }
    if (pointer && pointer->slotAddress != 0) {
        if (pointer->address == pointer->slotAddress) {
            return runtimePointerTable.resolve(pointer->slotAddress);
        }
        throw std::runtime_error(
            "interpreter cannot dereference a computed, converted, or "
            "integer-derived pointer");
    }
    if (rawPointerAddress(pointerValue) == 0) {
        throw std::runtime_error("cannot dereference a null pointer");
    }
    if (!runtimePointerTable.isRawAddress(rawPointerAddress(pointerValue))) {
        throw std::runtime_error(
            "interpreter cannot dereference a computed, converted, or "
            "integer-derived pointer");
    }
    const std::size_t width = pointerScalarWidth(elementType);
    if (width == 0) {
        throw std::runtime_error("interpreter raw dereference requires a scalar pointee type");
    }
    const auto bytes = readRuntimeBytes(rawPointerAddress(pointerValue), width);
    std::uint64_t bits = 0;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        bits |= static_cast<std::uint64_t>(bytes[index]) << (index * 8);
    }
    if (elementType.kind == zplus::semantic::TypeKind::Number) {
        return std::bit_cast<double>(bits);
    }
    if (elementType.kind == zplus::semantic::TypeKind::Pointer) {
        return RuntimePointer{static_cast<std::uintptr_t>(bits), 0};
    }
    if (elementType.kind == zplus::semantic::TypeKind::Boolean) {
        if (bits > 1) throw std::runtime_error("raw memory contains an invalid boolean value");
        return bits != 0;
    }
    return makeFixedInteger(bits, elementType.kind);
}

static void storePointerValue(
    const RuntimeValue& pointerValue,
    const zplus::semantic::Type& elementType,
    const RuntimeValue& value
) {
    const auto* pointer = std::get_if<RuntimePointer>(&pointerValue);
    if (pointer && pointer->aggregateBase != 0) {
        const std::size_t width = pointerScalarWidth(elementType);
        if (width == 0) {
            throw std::runtime_error(
                "interpreter native aggregate store requires a scalar pointee type");
        }
        if (pointer->address < pointer->aggregateBase ||
            pointer->address - pointer->aggregateBase >
                pointer->aggregateSize ||
            width > pointer->aggregateSize -
                (pointer->address - pointer->aggregateBase)) {
            throw std::runtime_error(
                "interpreter pointer write is outside live native aggregate storage");
        }
        std::uint64_t bits = 0;
        if (elementType.kind == zplus::semantic::TypeKind::Number) {
            bits = std::bit_cast<std::uint64_t>(toNumber(value));
        } else if (elementType.kind == zplus::semantic::TypeKind::Boolean) {
            if (!std::holds_alternative<bool>(value)) {
                throw std::runtime_error(
                    "boolean pointer store requires a boolean value");
            }
            bits = std::get<bool>(value) ? 1 : 0;
        } else if (elementType.kind == zplus::semantic::TypeKind::Pointer) {
            bits = rawPointerAddress(value);
        } else {
            if (const auto* sourcePointer = std::get_if<RuntimePointer>(&value)) {
                bits = static_cast<std::uint64_t>(sourcePointer->address);
            } else {
                bits = integerBits(value);
            }
        }
        std::vector<std::uint8_t> bytes(width);
        for (std::size_t index = 0; index < width; ++index) {
            bytes[index] =
                static_cast<std::uint8_t>((bits >> (index * 8)) & 0xff);
        }
        writeRuntimeBytes(pointer->address, bytes);
        return;
    }
    if (pointer && pointer->slotAddress != 0) {
        if (pointer->address == pointer->slotAddress) {
            runtimePointerTable.resolve(pointer->slotAddress) = value;
            return;
        }
        throw std::runtime_error(
            "interpreter cannot write through a computed, converted, or "
            "integer-derived pointer");
    }
    if (rawPointerAddress(pointerValue) == 0) {
        throw std::runtime_error("cannot write through a null pointer");
    }
    if (!runtimePointerTable.isRawAddress(rawPointerAddress(pointerValue))) {
        throw std::runtime_error(
            "interpreter cannot write through a computed, converted, or "
            "integer-derived pointer");
    }
    const std::size_t width = pointerScalarWidth(elementType);
    if (width == 0) {
        throw std::runtime_error("interpreter raw store requires a scalar pointee type");
    }
    std::uint64_t bits = 0;
    if (elementType.kind == zplus::semantic::TypeKind::Number) {
        bits = std::bit_cast<std::uint64_t>(toNumber(value));
    } else if (elementType.kind == zplus::semantic::TypeKind::Boolean) {
        if (!std::holds_alternative<bool>(value)) {
            throw std::runtime_error("boolean pointer store requires a boolean value");
        }
        bits = std::get<bool>(value) ? 1 : 0;
    } else if (elementType.kind == zplus::semantic::TypeKind::Pointer) {
        bits = rawPointerAddress(value);
    } else {
        if (const auto* sourcePointer = std::get_if<RuntimePointer>(&value)) {
            bits = static_cast<std::uint64_t>(sourcePointer->address);
        } else {
            bits = integerBits(value);
        }
    }
    std::vector<std::uint8_t> bytes(width);
    for (std::size_t index = 0; index < width; ++index) {
        bytes[index] = static_cast<std::uint8_t>((bits >> (index * 8)) & 0xff);
    }
    writeRuntimeBytes(rawPointerAddress(pointerValue), bytes);
}

static std::uintptr_t memoryAddress(const RuntimeValue& value, const char* name) {
    if (!std::holds_alternative<RuntimePointer>(value) &&
        !std::holds_alternative<std::int64_t>(value) &&
        !std::holds_alternative<FixedInteger>(value)) {
        throw std::runtime_error(std::string(name) + " must be a pointer or usize value");
    }
    return rawPointerAddress(value);
}

static std::size_t memoryLength(const RuntimeValue& value) {
    if (const auto* integer = std::get_if<FixedInteger>(&value)) {
        const unsigned width =
            zplus::semantic::integerWidthBits(integer->type);
        if (zplus::semantic::isSignedIntegerType(integer->type) && width != 0 &&
            (integer->bits & (std::uint64_t{1} << (width - 1))) != 0) {
            throw std::out_of_range(
                "memory length must be a nonnegative integer");
        }
        std::uint64_t bits = integer->bits;
        if (width < 64) bits &= (std::uint64_t{1} << width) - 1;
        if (bits > std::numeric_limits<std::size_t>::max()) {
            throw std::out_of_range(
                "memory length exceeds the host address space");
        }
        return static_cast<std::size_t>(bits);
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        if (*integer < 0) {
            throw std::out_of_range(
                "memory length must be a nonnegative integer");
        }
        return static_cast<std::size_t>(*integer);
    }
    const double length = toNumber(value);
    const double upperBound = std::ldexp(
        1.0, std::numeric_limits<std::size_t>::digits);
    if (!std::isfinite(length) || std::trunc(length) != length || length < 0 ||
        length >= upperBound) {
        throw std::out_of_range(
            "memory length must be a nonnegative integer");
    }
    return static_cast<std::size_t>(length);
}

static RuntimeValue executeMemoryIntrinsic(
    const std::string& callee, const std::vector<RuntimeValue>& arguments
) {
    const std::size_t count = memoryLength(arguments[2]);
    const std::uintptr_t destination = memoryAddress(arguments[0], "destination");
    if (callee == "__zp_memset") {
        const double rawByte = toNumber(arguments[1]);
        if (!std::isfinite(rawByte) || std::trunc(rawByte) != rawByte ||
            rawByte < 0 || rawByte > 255) {
            throw std::out_of_range("memset byte must be between 0 and 255");
        }
        std::vector<std::uint8_t> bytes(count, static_cast<std::uint8_t>(rawByte));
        writeRuntimeBytes(destination, bytes);
        return makeFixedInteger(destination, zplus::semantic::TypeKind::USize);
    }

    const std::uintptr_t source = memoryAddress(arguments[1], "source");
    if (callee == "__zp_memcmp") {
        const auto left = readRuntimeBytes(destination, count);
        const auto right = readRuntimeBytes(source, count);
        for (std::size_t index = 0; index < count; ++index) {
            if (left[index] != right[index]) {
                return FixedInteger{
                    static_cast<std::uint64_t>(static_cast<std::int64_t>(left[index]) -
                                               static_cast<std::int64_t>(right[index])),
                    zplus::semantic::TypeKind::I32};
            }
        }
        return FixedInteger{0, zplus::semantic::TypeKind::I32};
    }

    const auto bytes = readRuntimeBytes(source, count);
    writeRuntimeBytes(destination, bytes);
    return makeFixedInteger(destination, zplus::semantic::TypeKind::USize);
}

static std::uint64_t pointerElementStride(
    const zplus::semantic::Type& pointer,
    const zplus::ir::Module& module
) {
    if (pointer.kind != zplus::semantic::TypeKind::Pointer ||
        !pointer.elementType) {
        throw std::runtime_error("pointer arithmetic requires a typed pointer");
    }
    try {
        return zplus::ir::MemoryLayoutCalculator(module).sizeOf(
            *pointer.elementType);
    } catch (const std::exception& exception) {
        throw std::runtime_error(std::string("pointer arithmetic has no valid pointee layout: ") +
                                 exception.what());
    }
}


static const zplus::ir::BasicBlock* findBlock(
    const zplus::ir::Function& function,
    const std::string& label
) {

    for (const auto& block :
         function.blocks) {

        if (block.label == label) {
            return &block;
        }
    }

    return nullptr;
}


static ExecutionResult executeFunction(
    const zplus::ir::Module& module,
    const zplus::ir::Function& function,
    std::span<RuntimeValue> arguments,
    Environment* parentEnvironment = nullptr
);


static RuntimeValue builtinSay(
    const zplus::ir::Instruction& instruction,
    const Environment& environment
) {

    for (
        std::size_t i = 1;
        i < instruction.operands.size();
        ++i
    ) {

        const RuntimeValue value =
            resolveValue(
                instruction.operands[i],
                environment
            );

        std::cout <<
            valueToString(value);

        if (
            i + 1 <
            instruction.operands.size()
        ) {
            std::cout << ' ';
        }
    }

    std::cout << '\n';

    return false;
}


static RuntimeValue builtinPrint(
    const zplus::ir::Instruction& instruction,
    const Environment& environment
) {

    for (
        std::size_t i = 1;
        i < instruction.operands.size();
        ++i
    ) {

        const RuntimeValue value =
            resolveValue(
                instruction.operands[i],
                environment
            );

        std::cout <<
            valueToString(value);
    }

    return false;
}


static RuntimeValue builtinTime() {

    static const auto start =
        std::chrono::steady_clock::now();

    const auto now =
        std::chrono::steady_clock::now();

    const auto elapsed =
        std::chrono::duration_cast<
            std::chrono::milliseconds
        >(
            now - start
        ).count();

    return static_cast<double>(
        elapsed
    );
}

static RuntimeValue executeMemoryBuiltin(
    const std::string& callee,
    const zplus::ir::Instruction& instruction,
    const Environment& environment
) {
    const std::size_t argumentCount = instruction.operands.size() - 1;
    if (callee == "__zmemory_heapUsed" ||
        callee == "__zmemory_heapObjects" ||
        callee == "__zmemory_collect" ||
        callee == "__zmemory_collectionCount") {
        if (argumentCount != 0) {
            throw std::runtime_error(callee + " expects no arguments");
        }
        ManagedHeap& heap = managedHeap();
        if (callee == "__zmemory_heapUsed") {
            return static_cast<double>(heap.bytesUsed());
        }
        if (callee == "__zmemory_heapObjects") {
            return static_cast<double>(heap.objectCount());
        }
        if (callee == "__zmemory_collectionCount") {
            return static_cast<double>(heap.collectionCount());
        }
        heap.collect();
        return false;
    }

    if (callee == "__zmemory_setThreshold") {
        if (argumentCount != 1) {
            throw std::runtime_error("__zmemory_setThreshold expects one argument");
        }
        const double requested = toNumber(resolveValue(instruction.operands[1], environment));
        if (!std::isfinite(requested) ||
            std::floor(requested) != requested ||
            requested < static_cast<double>(ManagedHeap::minimumThreshold) ||
            requested > static_cast<double>(ManagedHeap::maximumThreshold)) {
            throw std::runtime_error(
                "memory threshold must be an integer from 1024 through 1099511627776 bytes"
            );
        }
        managedHeap().setThreshold(static_cast<std::size_t>(requested));
        return false;
    }

    throw std::runtime_error("unknown memory-management function '" + callee + "'");
}

static std::int64_t standardInteger(const RuntimeValue& value, const char* argument) {
    if (!isNumber(value)) {
        throw std::invalid_argument(std::string(argument) + " must be a number");
    }
    const double number = std::get<double>(value);
    if (!std::isfinite(number) || std::floor(number) != number ||
        number < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
        number >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        throw std::out_of_range(std::string(argument) + " must be a supported integer");
    }
    return static_cast<std::int64_t>(number);
}

static RuntimeValue executeStandardLibraryBuiltin(
    const std::string& callee,
    const zplus::ir::Instruction& instruction,
    Environment& environment
) {
    const std::size_t count = instruction.operands.size() - 1;
    const auto failArity = [&] {
        throw std::runtime_error(callee + " received an invalid number of arguments");
    };
    const auto value = [&](std::size_t index) {
        if (index >= count) failArity();
        return resolveValue(instruction.operands[index + 1], environment);
    };
    const auto text = [&](std::size_t index) {
        RuntimeValue argument = value(index);
        if (!isString(argument)) {
            throw std::invalid_argument(callee + " argument " +
                std::to_string(index + 1) + " must be a string");
        }
        return stringValue(argument);
    };
    const auto number = [&](std::size_t index) {
        RuntimeValue argument = value(index);
        if (!isNumber(argument)) {
            throw std::invalid_argument(callee + " argument " +
                std::to_string(index + 1) + " must be a number");
        }
        return std::get<double>(argument);
    };
    const auto integer = [&](std::size_t index) {
        const double argument = number(index);
        if (!std::isfinite(argument) || std::trunc(argument) != argument ||
            argument < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
            argument >= -static_cast<double>(std::numeric_limits<std::int64_t>::min())) {
            throw std::invalid_argument(callee + " argument " +
                std::to_string(index + 1) + " must be a finite integer");
        }
        return static_cast<std::int64_t>(argument);
    };
    const auto array = [&](std::size_t index) -> RuntimeArray& {
        RuntimeValue argument = value(index);
        if (!isArray(argument)) {
            throw std::invalid_argument(callee + " argument " +
                std::to_string(index + 1) + " must be an array");
        }
        return *std::get<RuntimeArrayPtr>(argument);
    };
    const std::string prefix = "__zstdlib_";
    const std::string audioPrefix = "__zaudio_";
    if (callee.rfind(audioPrefix, 0) == 0) {
        const std::string name = callee.substr(audioPrefix.size());
        if (name == "initialize") {
            if (count != 0) failArity();
            zplus::audio::initialize();
            return false;
        }
        if (name == "initialized") {
            if (count != 0) failArity();
            return zplus::audio::initialized();
        }
        if (name == "shutdown" || name == "unloadAll" ||
            name == "mute" || name == "unmute") {
            if (count != 0) failArity();
            if (name == "shutdown") zplus::audio::shutdown();
            else if (name == "unloadAll") zplus::audio::unloadAll();
            else if (name == "mute") zplus::audio::mute();
            else zplus::audio::unmute();
            return false;
        }
        if (name == "loadMusic" || name == "loadSound") {
            if (count != 1) failArity();
            return static_cast<double>(name == "loadMusic"
                ? zplus::audio::loadMusic(text(0))
                : zplus::audio::loadSound(text(0)));
        }
        if (name == "unload" || name == "play" || name == "pause" ||
            name == "resume" || name == "stop" || name == "isPlaying" ||
            name == "isPaused" || name == "isStopped" ||
            name == "getVolume" || name == "isLooping" ||
            name == "getPlaybackPosition" || name == "getDuration") {
            if (count != 1) failArity();
            const std::int64_t handle = integer(0);
            if (name == "unload") {
                zplus::audio::unload(handle);
                return false;
            }
            if (name == "play") {
                zplus::audio::play(handle);
                return false;
            }
            if (name == "pause") {
                zplus::audio::pause(handle);
                return false;
            }
            if (name == "resume") {
                zplus::audio::resume(handle);
                return false;
            }
            if (name == "stop") {
                zplus::audio::stop(handle);
                return false;
            }
            if (name == "isPlaying") return zplus::audio::isPlaying(handle);
            if (name == "isPaused") return zplus::audio::isPaused(handle);
            if (name == "isStopped") return zplus::audio::isStopped(handle);
            if (name == "getVolume") return zplus::audio::getVolume(handle);
            if (name == "isLooping") return zplus::audio::isLooping(handle);
            if (name == "getPlaybackPosition") {
                return zplus::audio::getPlaybackPosition(handle);
            }
            return zplus::audio::getDuration(handle);
        }
        if (name == "setVolume" || name == "setLooping" ||
            name == "setPlaybackPosition") {
            if (count != 2) failArity();
            const std::int64_t handle = integer(0);
            if (name == "setVolume") {
                zplus::audio::setVolume(handle, number(1));
            } else if (name == "setLooping") {
                RuntimeValue looping = value(1);
                if (!std::holds_alternative<bool>(looping)) {
                    throw std::invalid_argument(
                        callee + " argument 2 must be a boolean");
                }
                zplus::audio::setLooping(handle, std::get<bool>(looping));
            } else {
                zplus::audio::setPlaybackPosition(handle, number(1));
            }
            return false;
        }
        if (name == "setMasterVolume") {
            if (count != 1) failArity();
            zplus::audio::setMasterVolume(number(0));
            return false;
        }
        if (name == "getMasterVolume" || name == "isMuted" ||
            name == "deviceCount" || name == "defaultDevice") {
            if (count != 0) failArity();
            if (name == "getMasterVolume") return zplus::audio::getMasterVolume();
            if (name == "isMuted") return zplus::audio::isMuted();
            if (name == "deviceCount") {
                return static_cast<double>(zplus::audio::deviceCount());
            }
            return managedHeap().makeString(zplus::audio::defaultDevice());
        }
        if (name == "deviceName") {
            if (count != 1) failArity();
            return managedHeap().makeString(
                zplus::audio::deviceName(integer(0)));
        }
        if (name == "selectDevice") {
            if (count != 1) failArity();
            zplus::audio::selectDevice(text(0));
            return false;
        }
        throw std::invalid_argument("unknown audio operation '" + name + "'");
    }
    const std::string physicsPrefix = "__zphysics_";
    if (callee.rfind(physicsPrefix, 0) == 0) {
        const std::string name = callee.substr(physicsPrefix.size());
        const auto boolean = [&](std::size_t index) {
            RuntimeValue argument = value(index);
            if (!std::holds_alternative<bool>(argument)) {
                throw std::invalid_argument(callee + " argument " +
                    std::to_string(index + 1) + " must be a boolean");
            }
            return std::get<bool>(argument);
        };
        if (name == "createWorld") {
            if (count != 2) failArity();
            return static_cast<double>(zplus::physics::createWorld(number(0), number(1)));
        }
        if (name == "destroyWorld" || name == "destroyBody" ||
            name == "destroyShape" || name == "destroyJoint") {
            if (count != 1) failArity();
            const auto handle = integer(0);
            if (name == "destroyWorld") zplus::physics::destroyWorld(handle);
            else if (name == "destroyBody") zplus::physics::destroyBody(handle);
            else if (name == "destroyShape") zplus::physics::destroyShape(handle);
            else zplus::physics::destroyJoint(handle);
            return false;
        }
        if (name == "getGravityX" || name == "getGravityY" ||
            name == "isPaused" || name == "bodyCount" ||
            name == "shapeCount" || name == "contactCount" ||
            name == "getPositionX" || name == "getPositionY" ||
            name == "getRotation" || name == "getVelocityX" ||
            name == "getVelocityY" || name == "getAngularVelocity" ||
            name == "getMass" || name == "raycastFraction" ||
            name == "raycastPointX" || name == "raycastPointY" ||
            name == "raycastNormalX" || name == "raycastNormalY") {
            if (count != 1) failArity();
            const auto handle = integer(0);
            if (name == "getGravityX") return zplus::physics::getGravityX(handle);
            if (name == "getGravityY") return zplus::physics::getGravityY(handle);
            if (name == "isPaused") return zplus::physics::isPaused(handle);
            if (name == "bodyCount") return static_cast<double>(zplus::physics::bodyCount(handle));
            if (name == "shapeCount") return static_cast<double>(zplus::physics::shapeCount(handle));
            if (name == "contactCount") return static_cast<double>(zplus::physics::contactCount(handle));
            if (name == "getPositionX") return zplus::physics::getPositionX(handle);
            if (name == "getPositionY") return zplus::physics::getPositionY(handle);
            if (name == "getRotation") return zplus::physics::getRotation(handle);
            if (name == "getVelocityX") return zplus::physics::getVelocityX(handle);
            if (name == "getVelocityY") return zplus::physics::getVelocityY(handle);
            if (name == "getAngularVelocity") return zplus::physics::getAngularVelocity(handle);
            if (name == "getMass") return zplus::physics::getMass(handle);
            if (name == "raycastFraction") return zplus::physics::raycastFraction(handle);
            if (name == "raycastPointX") return zplus::physics::raycastPointX(handle);
            if (name == "raycastPointY") return zplus::physics::raycastPointY(handle);
            if (name == "raycastNormalX") return zplus::physics::raycastNormalX(handle);
            return zplus::physics::raycastNormalY(handle);
        }
        if (name == "setGravity" || name == "setPosition" ||
            name == "setVelocity" || name == "applyForce" ||
            name == "applyImpulse") {
            if (count != 3) failArity();
            const auto handle = integer(0);
            if (name == "setGravity") zplus::physics::setGravity(handle, number(1), number(2));
            else if (name == "setPosition") zplus::physics::setPosition(handle, number(1), number(2));
            else if (name == "setVelocity") zplus::physics::setVelocity(handle, number(1), number(2));
            else if (name == "applyForce") zplus::physics::applyForce(handle, number(1), number(2));
            else zplus::physics::applyImpulse(handle, number(1), number(2));
            return false;
        }
        if (name == "setFixedTimeStep" || name == "setIterations" ||
            name == "setPaused" || name == "update" ||
            name == "setRotation" || name == "setAngularVelocity" ||
            name == "setMass" || name == "setLinearDamping" ||
            name == "setAngularDamping" || name == "applyTorque") {
            if (count != 2) failArity();
            const auto handle = integer(0);
            if (name == "setFixedTimeStep") zplus::physics::setFixedTimeStep(handle, number(1));
            else if (name == "setIterations") zplus::physics::setIterations(handle, integer(1));
            else if (name == "setPaused") zplus::physics::setPaused(handle, boolean(1));
            else if (name == "update") zplus::physics::update(handle, number(1));
            else if (name == "setRotation") zplus::physics::setRotation(handle, number(1));
            else if (name == "setAngularVelocity") zplus::physics::setAngularVelocity(handle, number(1));
            else if (name == "setMass") zplus::physics::setMass(handle, number(1));
            else if (name == "setLinearDamping") zplus::physics::setLinearDamping(handle, number(1));
            else if (name == "setAngularDamping") zplus::physics::setAngularDamping(handle, number(1));
            else zplus::physics::applyTorque(handle, number(1));
            return false;
        }
        if (name == "createBody") {
            if (count != 4) failArity();
            return static_cast<double>(zplus::physics::createBody(
                integer(0), text(1), number(2), number(3)));
        }
        if (name == "createCircle" || name == "createBox" ||
            name == "createPolygon") {
            if ((name == "createBox" && count != 4) ||
                (name != "createBox" && count != 3)) failArity();
            const auto world = integer(0);
            const auto body = integer(1);
            if (name == "createCircle") {
                return static_cast<double>(zplus::physics::createCircle(world, body, number(2)));
            }
            if (name == "createBox") {
                return static_cast<double>(zplus::physics::createBox(
                    world, body, number(2), number(3)));
            }
            return static_cast<double>(zplus::physics::createPolygon(world, body, text(2)));
        }
        if (name == "createSegment") {
            if (count != 6) failArity();
            return static_cast<double>(zplus::physics::createSegment(
                integer(0), integer(1), number(2), number(3), number(4), number(5)));
        }
        if (name == "setCollisionCategory" || name == "setCollisionMask" ||
            name == "setSensor" || name == "setFriction" ||
            name == "setRestitution" || name == "setDensity" ||
            name == "setMouseJointTarget") {
            const std::size_t expected = name == "setMouseJointTarget" ? 3 : 2;
            if (count != expected) failArity();
            const auto handle = integer(0);
            if (name == "setCollisionCategory")
                zplus::physics::setCollisionCategory(handle, integer(1));
            else if (name == "setCollisionMask")
                zplus::physics::setCollisionMask(handle, integer(1));
            else if (name == "setSensor")
                zplus::physics::setSensor(handle, boolean(1));
            else if (name == "setFriction")
                zplus::physics::setFriction(handle, number(1));
            else if (name == "setRestitution")
                zplus::physics::setRestitution(handle, number(1));
            else if (name == "setDensity")
                zplus::physics::setDensity(handle, number(1));
            else zplus::physics::setMouseJointTarget(handle, number(1), number(2));
            return false;
        }
        if (name == "isTouching") {
            if (count != 2) failArity();
            return zplus::physics::isTouching(integer(0), integer(1));
        }
        if (name == "collisionStarted" || name == "collisionEnded") {
            if (count != 3) failArity();
            return name == "collisionStarted"
                ? zplus::physics::collisionStarted(integer(0), integer(1), integer(2))
                : zplus::physics::collisionEnded(integer(0), integer(1), integer(2));
        }
        if (name == "createDistanceJoint") {
            if (count != 4) failArity();
            return static_cast<double>(zplus::physics::createDistanceJoint(
                integer(0), integer(1), integer(2), number(3)));
        }
        if (name == "createRevoluteJoint" || name == "createWeldJoint") {
            if (count != 5) failArity();
            const auto world = integer(0);
            const auto bodyA = integer(1);
            const auto bodyB = integer(2);
            return static_cast<double>(name == "createRevoluteJoint"
                ? zplus::physics::createRevoluteJoint(
                    world, bodyA, bodyB, number(3), number(4))
                : zplus::physics::createWeldJoint(
                    world, bodyA, bodyB, number(3), number(4)));
        }
        if (name == "createMouseJoint") {
            if (count != 5) failArity();
            return static_cast<double>(zplus::physics::createMouseJoint(
                integer(0), integer(1), number(2), number(3), number(4)));
        }
        if (name == "raycast" || name == "pointQuery" ||
            name == "areaQuery" || name == "queryBodyAt") {
            if ((name == "raycast" && count != 5) ||
                (name == "pointQuery" && count != 3) ||
                (name == "areaQuery" && count != 5) ||
                (name == "queryBodyAt" && count != 2)) failArity();
            if (name == "raycast") return static_cast<double>(
                zplus::physics::raycast(integer(0), number(1), number(2), number(3), number(4)));
            if (name == "pointQuery") return static_cast<double>(
                zplus::physics::pointQuery(integer(0), number(1), number(2)));
            if (name == "areaQuery") return static_cast<double>(
                zplus::physics::areaQuery(integer(0), number(1), number(2), number(3), number(4)));
            return static_cast<double>(zplus::physics::queryBodyAt(integer(0), integer(1)));
        }
        if (name == "setQueryFilter") {
            if (count != 3) failArity();
            zplus::physics::setQueryFilter(integer(0), integer(1), integer(2));
            return false;
        }
        throw std::invalid_argument("unknown physics operation '" + name + "'");
    }
    const std::string httpPrefix = "__zhttp_";
    if (callee.rfind(httpPrefix, 0) == 0) {
        const std::string name = callee.substr(httpPrefix.size());
        if (name == "serverCreate") {
            if (count != 2) failArity();
            return static_cast<double>(zplus::http::createServer(
                text(0), integer(1)));
        }
        if (name == "serverStart" || name == "serverRunning" ||
            name == "serverPort" || name == "serverStop") {
            if (count != 1) failArity();
            const auto handle = integer(0);
            if (name == "serverStart") return zplus::http::startServer(handle);
            if (name == "serverRunning") return zplus::http::serverRunning(handle);
            if (name == "serverPort") return static_cast<double>(
                zplus::http::serverPort(handle));
            zplus::http::stopServer(handle);
            return 0.0;
        }
        if (name == "serverNext") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::http::nextRequest(
                integer(0), integer(1)));
        }
        if (name == "serverRespond") {
            if (count != 5) failArity();
            return zplus::http::respond(
                integer(0), integer(1), integer(2), text(3), text(4));
        }
        if (name == "serverRespondBinary") {
            if (count != 5) failArity();
            return zplus::http::respondBinary(
                integer(0), integer(1), integer(2), text(3), text(4));
        }
        if (name == "serverConfigure") {
            if (count != 3) failArity();
            zplus::http::configureServer(integer(0), integer(1), integer(2));
            return 0.0;
        }
        if (name == "configureCors") {
            if (count != 4) failArity();
            zplus::http::configureCors(
                integer(0), text(1), text(2), text(3));
            return 0.0;
        }
        if (name == "routeParams") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::http::routeParams(
                text(0), text(1)));
        }
        if (name == "queryValue") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::http::queryValue(
                text(0), text(1)));
        }
        if (name == "requestHeader") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::http::requestHeader(
                text(0), text(1)));
        }
        if (name == "clientRequest") {
            if (count != 5) failArity();
            return managedHeap().makeString(zplus::http::clientRequest(
                text(0), text(1), text(2), text(3), integer(4)));
        }
        if (name == "clientRequestBinary") {
            if (count != 5) failArity();
            return managedHeap().makeString(zplus::http::clientRequestBinary(
                text(0), text(1), text(2), text(3), integer(4)));
        }
        throw std::invalid_argument("unknown HTTP operation '" + name + "'");
    }
    const std::string webPrefix = "__zweb_";
    if (callee.rfind(webPrefix, 0) == 0) {
        const std::string name = callee.substr(webPrefix.size());
        if (name == "urlEncode" || name == "urlDecode" || name == "parseUrl" ||
            name == "parseForm" || name == "parseCookies" || name == "securityHeaders" ||
            name == "mimeType") {
            if (count != 1) failArity();
            if (name == "urlEncode") return managedHeap().makeString(
                zplus::web::urlEncode(text(0)));
            if (name == "urlDecode") return managedHeap().makeString(
                zplus::web::urlDecode(text(0)));
            if (name == "parseUrl") return managedHeap().makeString(
                zplus::web::parseUrl(text(0)));
            if (name == "parseForm") return managedHeap().makeString(
                zplus::web::parseForm(text(0)));
            if (name == "parseCookies") return managedHeap().makeString(
                zplus::web::parseCookies(text(0)));
            if (name == "securityHeaders") return managedHeap().makeString(
                zplus::web::securityHeaders(text(0)));
            return managedHeap().makeString(zplus::web::mimeType(text(0)));
        }
        if (name == "buildUrl") {
            if (count != 6) failArity();
            return managedHeap().makeString(zplus::web::buildUrl(
                text(0), text(1), text(2), text(3), text(4), text(5)));
        }
        if (name == "cookieHeader") {
            if (count != 8) failArity();
            return managedHeap().makeString(zplus::web::cookieHeader(
                text(0), text(1), integer(2), text(3), text(4),
                toBool(value(5)), toBool(value(6)), text(7)));
        }
        if (name == "cookieHeaderExpires") {
            if (count != 9) failArity();
            return managedHeap().makeString(zplus::web::cookieHeaderExpires(
                text(0), text(1), integer(2), text(3), text(4), text(5),
                toBool(value(6)), toBool(value(7)), text(8)));
        }
        if (name == "routeAdd") {
            if (count != 4) failArity();
            return managedHeap().makeString(zplus::web::routeAdd(
                text(0), text(1), text(2), text(3)));
        }
        if (name == "routeGroup") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::routeGroup(
                text(0), text(1)));
        }
        if (name == "routeMatch") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::routeMatch(
                text(0), text(1), text(2)));
        }
        if (name == "routeAddConfigured") {
            if (count != 6) failArity();
            return managedHeap().makeString(zplus::web::routeAddConfigured(
                text(0), text(1), text(2), text(3), text(4), text(5)));
        }
        if (name == "routeUrl") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::routeUrl(
                text(0), text(1), text(2)));
        }
        if (name == "response" || name == "jsonResponse") {
            if (count != 3) failArity();
            return managedHeap().makeString(name == "response"
                ? zplus::web::response(integer(0), text(1), text(2))
                : zplus::web::jsonResponse(integer(0), text(1), text(2)));
        }
        if (name == "parseJsonBody") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::web::parseJsonBody(text(0)));
        }
        if (name == "notFoundResponse") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::web::notFoundResponse(text(0)));
        }
        if (name == "methodNotAllowedResponse") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::methodNotAllowedResponse(
                text(0), text(1)));
        }
        if (name == "staticFile") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::staticFile(
                text(0), text(1), integer(2)));
        }
        if (name == "respondFile") {
            if (count != 7) failArity();
            return zplus::web::respondFile(
                integer(0), integer(1), integer(2), text(3),
                text(4), text(5), integer(6));
        }
        if (name == "respondStatic") {
            if (count != 9) failArity();
            return zplus::web::respondStatic(
                integer(0), integer(1), integer(2), text(3), text(4),
                text(5), text(6), integer(7), text(8));
        }
        if (name == "parseMultipart") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::parseMultipart(
                text(0), integer(1)));
        }
        if (name == "saveUpload") {
            if (count != 5) failArity();
            return managedHeap().makeString(zplus::web::saveUpload(
                text(0), integer(1), text(2), text(3), integer(4)));
        }
        if (name == "validateForm") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::validateForm(
                text(0), text(1)));
        }
        if (name == "formHas") {
            if (count != 2) failArity();
            return zplus::web::formHas(text(0), text(1));
        }
        if (name == "formNumber") {
            if (count != 2) failArity();
            return zplus::web::formNumber(text(0), text(1));
        }
        if (name == "loadTemplate") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::loadTemplate(
                text(0), text(1), integer(2)));
        }
        if (name == "renderTemplate") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::renderTemplate(
                text(0), text(1)));
        }
        if (name == "middlewareUse") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::middlewareUse(
                text(0), text(1), text(2)));
        }
        if (name == "middlewareBefore") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::middlewareBefore(
                text(0), text(1)));
        }
        if (name == "middlewareAfter") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::middlewareAfter(
                text(0), text(1), text(2)));
        }
        if (name == "sessionStoreCreate") {
            if (count != 0) failArity();
            return static_cast<double>(zplus::web::sessionStoreCreate());
        }
        if (name == "sessionStoreClose") {
            if (count != 1) failArity();
            zplus::web::sessionStoreClose(integer(0));
            return 0.0;
        }
        if (name == "sessionCreate") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::sessionCreate(
                integer(0), integer(1)));
        }
        if (name == "sessionSet") {
            if (count != 4) failArity();
            return zplus::web::sessionSet(
                integer(0), text(1), text(2), text(3));
        }
        if (name == "sessionGet") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::sessionGet(
                integer(0), text(1), text(2)));
        }
        if (name == "sessionHas") {
            if (count != 3) failArity();
            return zplus::web::sessionHas(
                integer(0), text(1), text(2));
        }
        if (name == "sessionInvalidate") {
            if (count != 2) failArity();
            return zplus::web::sessionInvalidate(integer(0), text(1));
        }
        if (name == "sessionRotate") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::web::sessionRotate(
                integer(0), text(1), integer(2)));
        }
        if (name == "sessionCsrfToken") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::web::sessionCsrfToken(
                integer(0), text(1)));
        }
        if (name == "sessionValidateCsrf") {
            if (count != 3) failArity();
            return zplus::web::sessionValidateCsrf(
                integer(0), text(1), text(2));
        }
        if (name == "sessionCookie") {
            if (count != 5) failArity();
            return managedHeap().makeString(zplus::web::sessionCookie(
                text(0), text(1), integer(2), toBool(value(3)), text(4)));
        }
        throw std::invalid_argument("unknown ZWeb operation '" + name + "'");
    }
    const std::string sqlitePrefix = "__zsqlite_";
    if (callee.rfind(sqlitePrefix, 0) == 0) {
        const std::string name = callee.substr(sqlitePrefix.size());
        if (name == "open") {
            if (count != 1) failArity();
            return static_cast<double>(zplus::sqlite::openDatabase(text(0)));
        }
        if (name == "close") {
            if (count != 1) failArity();
            zplus::sqlite::closeDatabase(integer(0));
            return 0.0;
        }
        if (name == "execute") {
            if (count != 3) failArity();
            return static_cast<double>(zplus::sqlite::execute(
                integer(0), text(1), text(2)));
        }
        if (name == "query") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::sqlite::query(
                integer(0), text(1), text(2)));
        }
        if (name == "changes") {
            if (count != 1) failArity();
            return static_cast<double>(zplus::sqlite::changes(integer(0)));
        }
        throw std::invalid_argument("unknown SQLite operation '" + name + "'");
    }
    const std::string jsonPrefix = "__zjson_";
    if (callee.rfind("__zdata_", 0) == 0) {
        const auto delimiter = [&](std::size_t index) {
            const std::string value = text(index);
            if (value.size() != 1) throw std::invalid_argument("CSV delimiter must be one byte");
            return value[0];
        };
        const std::string operation = callee.substr(8);
        const auto separator = operation.find('_');
        if (separator == std::string::npos) throw std::invalid_argument("invalid data builtin");
        const std::string module = operation.substr(0, separator);
        const std::string name = operation.substr(separator + 1);
        if (module == "csv") {
            if (count != 2) failArity();
            if (name == "parse") return managedHeap().makeString(
            zplus::data::csvParse(text(0), delimiter(1)));
            if (name == "serialize") return managedHeap().makeString(
            zplus::data::csvSerialize(text(0), delimiter(1)));
            if (name == "parseWithHeaders") return managedHeap().makeString(
                zplus::data::csvParseWithHeaders(text(0), delimiter(1)));
            if (name == "field") {
                if (count != 2) failArity();
                return managedHeap().makeString(zplus::data::csvField(text(0), text(1)));
            }
            throw std::invalid_argument("unknown CSV operation '" + name + "'");
        }
        if (module == "binary") {
        if (name == "length") {
            if (count != 1) failArity();
            return static_cast<double>(zplus::data::binaryLength(text(0)));
        }
        if (name == "append") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::data::binaryAppend(text(0), text(1)));
        }
        if (name == "insert") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::data::binaryInsert(
                text(0), integer(1), text(2)));
        }
        if (name == "remove") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::data::binaryRemove(
                text(0), integer(1), integer(2)));
        }
        if (name == "copy") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::data::binaryCopy(text(0)));
        }
        if (name == "compare") {
            if (count != 2) failArity();
            return static_cast<double>(zplus::data::binaryCompare(text(0), text(1)));
        }
        if (name == "toHex") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::data::binaryToHex(text(0)));
        }
        if (name == "fromHex") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::data::binaryFromHex(text(0)));
        }
        if (name == "toBase64") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::data::binaryToBase64(text(0)));
        }
        if (name == "fromBase64") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::data::binaryFromBase64(text(0)));
        }
        if (name == "slice") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::data::binarySlice(
                text(0), integer(1), integer(2)));
        }
        if (name == "readInteger") {
            if (count != 5) failArity();
            if (!isBoolean(value(3)) || !isBoolean(value(4)))
                throw std::invalid_argument("binary endian and signed flags must be booleans");
            return static_cast<double>(zplus::data::binaryReadInteger(
                text(0), integer(1), integer(2), std::get<bool>(value(3)), std::get<bool>(value(4))));
        }
        if (name == "writeInteger") {
            if (count != 5) failArity();
            if (!isBoolean(value(4))) throw std::invalid_argument("binary endian flag must be boolean");
            return managedHeap().makeString(zplus::data::binaryWriteInteger(
                text(0), integer(1), integer(2), integer(3), std::get<bool>(value(4))));
        }
        if (name == "readFloat") {
            if (count != 4) failArity();
            if (!isBoolean(value(3))) throw std::invalid_argument("binary endian flag must be boolean");
            return zplus::data::binaryReadFloat(
                text(0), integer(1), integer(2), std::get<bool>(value(3)));
        }
        if (name == "writeFloat") {
            if (count != 5) failArity();
            if (!isBoolean(value(4))) throw std::invalid_argument("binary endian flag must be boolean");
            return managedHeap().makeString(zplus::data::binaryWriteFloat(
                text(0), integer(1), integer(2), number(3), std::get<bool>(value(4))));
        }
            throw std::invalid_argument("unknown binary operation '" + name + "'");
        }
        if (module == "xml") {
            if (name == "valid") { if(count!=1)failArity(); return zplus::xml::valid(text(0)); }
            if (name == "children" || name == "findAll") { if(count!=2)failArity(); return managedHeap().makeString(name=="children"?zplus::xml::children(text(0),text(1)):zplus::xml::findAll(text(0),text(1))); }
            if (name == "rootName" || name == "serialize" || name == "create") { if(count!=1)failArity(); return managedHeap().makeString(name=="rootName"?zplus::xml::rootName(text(0)):name=="serialize"?zplus::xml::serialize(text(0)):zplus::xml::create(text(0))); }
            if (name == "text") { if(count!=2)failArity(); return managedHeap().makeString(zplus::xml::text(text(0),text(1))); }
            if (name == "attribute" || name == "removeAttribute") { if(count!=3)failArity(); return managedHeap().makeString(name=="attribute"?zplus::xml::attribute(text(0),text(1),text(2)):zplus::xml::removeAttribute(text(0),text(1),text(2))); }
            if (name == "setAttribute" || name == "appendElement") { if(count!=4)failArity(); return managedHeap().makeString(name=="setAttribute"?zplus::xml::setAttribute(text(0),text(1),text(2),text(3)):zplus::xml::appendElement(text(0),text(1),text(2),text(3))); }
            throw std::invalid_argument("unknown XML operation '"+name+"'");
        }
        if (module == "compression") {
            if(count!=3)failArity(); const auto level=integer(2);
            return managedHeap().makeString(name=="compress"?zplus::compression::compressHex(text(0),text(1),level):name=="decompress"?zplus::compression::decompressHex(text(0),text(1),level):throw std::invalid_argument("unknown compression operation"));
        }
        if (module == "archive") {
            if(name=="list"){if(count!=1)failArity();return managedHeap().makeString(zplus::archive::list(text(0)));}
            if(name=="read"){if(count!=3)failArity();return managedHeap().makeString(zplus::archive::read(text(0),text(1),integer(2)));}
            if(name=="add"){if(count!=4)failArity();if(!isBoolean(value(3)))throw std::invalid_argument("archive overwrite must be boolean");zplus::archive::add(text(0),text(1),text(2),std::get<bool>(value(3)));return false;}
            if(name=="remove"){if(count!=2)failArity();return zplus::archive::remove(text(0),text(1));}
            if(name=="extract"){if(count!=5)failArity();if(!isBoolean(value(3)))throw std::invalid_argument("archive overwrite must be boolean");zplus::archive::extract(text(0),text(1),text(2),std::get<bool>(value(3)),integer(4));return false;}
            throw std::invalid_argument("unknown archive operation '"+name+"'");
        }
        throw std::invalid_argument("unknown data module '" + module + "'");
    }
    if (callee.rfind(jsonPrefix, 0) == 0) {
        const std::string name = callee.substr(jsonPrefix.size());
        if (name == "valid") {
            if (count != 1) failArity();
            return zplus::json::valid(text(0));
        }
        if (name == "compact") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::json::compact(text(0)));
        }
        if (name == "quote") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::json::quote(text(0)));
        }
        if (name == "get" || name == "getString" || name == "getNumber" ||
            name == "getBoolean" || name == "arrayLength" || name == "kind") {
            if (count != 2) failArity();
            const std::string source = text(0);
            const std::string pointer = text(1);
            if (name == "get") return managedHeap().makeString(zplus::json::getRaw(source, pointer));
            if (name == "getString") {
                return managedHeap().makeString(zplus::json::getString(source, pointer));
            }
            if (name == "getNumber") {
                return zplus::json::getNumber(source, pointer);
            }
            if (name == "getBoolean") {
                return zplus::json::getBoolean(source, pointer);
            }
            if (name == "arrayLength") {
                return static_cast<double>(zplus::json::arrayLength(source, pointer));
            }
            return managedHeap().makeString(zplus::json::valueKind(source, pointer));
        }
        if (name == "arrayGet") {
            if (count != 3) failArity();
            const double indexValue = number(2);
            if (!std::isfinite(indexValue) || std::trunc(indexValue) != indexValue ||
                indexValue < 0 ||
                indexValue > static_cast<double>(std::numeric_limits<std::size_t>::max())) {
                throw std::invalid_argument("JSON array index must be a non-negative integer");
            }
            return managedHeap().makeString(zplus::json::arrayGet(
                text(0), text(1), static_cast<std::size_t>(indexValue)));
        }
        throw std::invalid_argument("unknown JSON operation '" + name + "'");
    }
    if (callee.rfind(prefix, 0) != 0) {
        throw std::invalid_argument("invalid standard-library builtin '" + callee + "'");
    }
    const std::string operation = callee.substr(prefix.size());

    if (operation.rfind("math_", 0) == 0) {
        const std::string name = operation.substr(5);
        if (name == "pi" || name == "e") {
            if (count != 0) failArity();
            return zplus::stdlib::mathConstant(name);
        }
        if (name == "min" || name == "max" || name == "pow") {
            if (count != 2) failArity();
            return zplus::stdlib::mathBinary(name, number(0), number(1));
        }
        if (count != 1) failArity();
        return zplus::stdlib::mathUnary(name, number(0));
    }
    if (operation.rfind("string_", 0) == 0) {
        const std::string name = operation.substr(7);
        if (name == "length") {
            if (count != 1) failArity();
            return static_cast<double>(zplus::stdlib::stringLength(text(0)));
        }
        if (name == "split") {
            if (count != 2) failArity();
            const auto parts = zplus::stdlib::split(text(0), text(1));
            std::vector<RuntimeValue> values;
            values.reserve(parts.size());
            ManagedHeap& heap = managedHeap();
            for (const auto& part : parts) {
                values.emplace_back(heap.makeString(
                    part, std::span<const RuntimeValue>(values)));
            }
            return heap.makeArray(std::move(values));
        }
        if (name == "join") {
            if (count != 2) failArity();
            RuntimeArray& values = array(0);
            std::vector<std::string> strings;
            strings.reserve(values.elements.size());
            for (const RuntimeValue& item : values.elements) {
                if (!isString(item)) {
                    throw std::invalid_argument("join expects an array of strings");
                }
                strings.push_back(stringValue(item));
            }
            return managedHeap().makeString(
                zplus::stdlib::stringJoin(strings, text(1)));
        }
        if (name == "replace") {
            if (count != 3) failArity();
            return managedHeap().makeString(
                zplus::stdlib::stringReplace(text(0), text(1), text(2)));
        }
        if (name == "substring") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::stdlib::substring(
                text(0), standardInteger(value(1), "substring start"),
                standardInteger(value(2), "substring length")));
        }
        if (name == "repeat") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::stdlib::repeat(
                text(0), standardInteger(value(1), "repeat count")));
        }
        if (name == "indexOf" || name == "lastIndexOf") {
            if (count != 2) failArity();
            return static_cast<double>(zplus::stdlib::stringIndexOf(
                text(0), text(1), name == "lastIndexOf"));
        }
        if (name == "byteLength") {
            if (count != 1) failArity();
            return static_cast<double>(zplus::stdlib::stringByteLength(text(0)));
        }
        if (name == "isValidUtf8") {
            if (count != 1) failArity();
            return zplus::stdlib::stringIsValidUtf8(text(0));
        }
        if (name == "byteOffsetOf" || name == "codePointAt") {
            if (count != 2) failArity();
            const auto index = standardInteger(value(1), "code point index");
            return name == "byteOffsetOf"
                ? RuntimeValue{static_cast<double>(zplus::stdlib::stringByteOffsetOf(text(0), index))}
                : RuntimeValue{static_cast<double>(zplus::stdlib::stringCodePointAt(text(0), index))};
        }
        if (name == "fromCodePoint") {
            if (count != 1) failArity();
            return managedHeap().makeString(zplus::stdlib::stringFromCodePoint(
                standardInteger(value(0), "code point")));
        }
        if (name == "isAscii" || name == "toAscii") {
            if (count != 1) failArity();
            if (name == "isAscii") return zplus::stdlib::stringIsAscii(text(0));
            return managedHeap().makeString(zplus::stdlib::stringToAscii(text(0)));
        }
        if (name == "slice") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::stdlib::stringSlice(
                text(0), standardInteger(value(1), "slice start"),
                standardInteger(value(2), "slice end")));
        }
        if (name == "count") {
            if (count != 2) failArity();
            return static_cast<double>(zplus::stdlib::stringCount(text(0), text(1)));
        }
        if (name == "padStart" || name == "padEnd") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::stdlib::stringPad(
                text(0), standardInteger(value(1), "padding length"), text(2),
                name == "padStart"));
        }
        if (name == "insert" || name == "remove") {
            if (count != 3) failArity();
            const auto index = standardInteger(value(1), "code point index");
            if (name == "insert") {
                return managedHeap().makeString(zplus::stdlib::stringInsert(
                    text(0), index, text(2)));
            }
            return managedHeap().makeString(zplus::stdlib::stringRemove(
                text(0), index, standardInteger(value(2), "remove count")));
        }
        if (name == "compare") {
            if (count != 2) failArity();
            return static_cast<double>(zplus::stdlib::stringCompare(text(0), text(1)));
        }
        if (name == "equalsIgnoreCase") {
            if (count != 2) failArity();
            return zplus::stdlib::stringEqualsIgnoreCase(text(0), text(1));
        }
        if (name == "isWhitespace" || name == "isNumeric" || name == "isAlphabetic") {
            if (count != 1) failArity();
            if (name == "isWhitespace") return zplus::stdlib::stringIsWhitespace(text(0));
            if (name == "isNumeric") return zplus::stdlib::stringIsNumeric(text(0));
            return zplus::stdlib::stringIsAlphabetic(text(0));
        }
        if (name == "normalize") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::stdlib::stringNormalize(text(0), text(1)));
        }
        if (name == "regexMatches" || name == "regexFind" || name == "regexGroup") {
            if (count != (name == "regexGroup" ? 3 : 2)) failArity();
            if (name == "regexMatches") return zplus::stdlib::stringRegexMatches(text(0), text(1));
            if (name == "regexFind") {
                return managedHeap().makeString(zplus::stdlib::stringRegexFind(text(0), text(1)));
            }
            return managedHeap().makeString(zplus::stdlib::stringRegexGroup(
                text(0), text(1), standardInteger(value(2), "regular expression group index")));
        }
        if (name == "regexReplace" || name == "regexReplaceFirst") {
            if (count != 3) failArity();
            return managedHeap().makeString(zplus::stdlib::stringRegexReplace(
                text(0), text(1), text(2), name == "regexReplace"));
        }
        if (name == "hexEncode" || name == "hexDecode" ||
            name == "base64Encode" || name == "base64Decode" ||
            name == "urlEncode" || name == "urlDecode" ||
            name == "jsonEscape" || name == "jsonUnescape") {
            if (count != 1) failArity();
            const std::string input = text(0);
            if (name == "hexEncode") return managedHeap().makeString(zplus::stdlib::stringHexEncode(input));
            if (name == "hexDecode") return managedHeap().makeString(zplus::stdlib::stringHexDecode(input));
            if (name == "base64Encode") return managedHeap().makeString(zplus::stdlib::stringBase64Encode(input));
            if (name == "base64Decode") return managedHeap().makeString(zplus::stdlib::stringBase64Decode(input));
            if (name == "urlEncode") return managedHeap().makeString(zplus::stdlib::stringUrlEncode(input));
            if (name == "urlDecode") return managedHeap().makeString(zplus::stdlib::stringUrlDecode(input));
            if (name == "jsonEscape") return managedHeap().makeString(zplus::stdlib::stringJsonEscape(input));
            return managedHeap().makeString(zplus::stdlib::stringJsonUnescape(input));
        }
        if (name == "formatNumber") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::stdlib::stringFormatNumber(
                number(0), standardInteger(value(1), "number precision")));
        }
        if (name == "formatInteger") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::stdlib::stringFormatInteger(
                standardInteger(value(0), "integer value"),
                standardInteger(value(1), "integer base")));
        }
        if (name == "contains" || name == "startsWith" || name == "endsWith") {
            if (count != 2) failArity();
            const std::string result =
                zplus::stdlib::stringBinary(name, text(0), text(1));
            return result == "true";
        }
        if (count != 1) failArity();
        return managedHeap().makeString(zplus::stdlib::stringUnary(name, text(0)));
    }
    if (operation.rfind("collections_", 0) == 0) {
        const std::string name = operation.substr(12);
        if (count != (name == "contains" || name == "count" ? 2 : 1)) failArity();
        RuntimeArray& items = array(0);
        const auto numericItems = [&] {
            std::vector<double> numbers;
            numbers.reserve(items.elements.size());
            for (const RuntimeValue& item : items.elements) {
                if (!isNumber(item)) {
                    throw std::invalid_argument("numeric collection operation requires number[]");
                }
                numbers.push_back(std::get<double>(item));
            }
            return numbers;
        };
        if (name == "isEmpty") return items.elements.empty();
        if (name == "contains" || name == "count") {
            const double sought = number(1);
            const auto matches = [&sought](const RuntimeValue& item) {
                return isNumber(item) && std::get<double>(item) == sought;
            };
            const std::size_t occurrences = static_cast<std::size_t>(
                std::count_if(items.elements.begin(), items.elements.end(), matches));
            return name == "contains"
                ? RuntimeValue{occurrences != 0}
                : RuntimeValue{static_cast<double>(occurrences)};
        }
        if (name == "first" || name == "last") {
            if (items.elements.empty()) {
                throw std::out_of_range(name + " cannot be used with an empty array");
            }
            const RuntimeValue& result =
                name == "first" ? items.elements.front() : items.elements.back();
            if (!isNumber(result)) {
                throw std::invalid_argument(name + " requires number[]");
            }
            return result;
        }
        std::vector<double> numbers = numericItems();
        if (name == "sum" || name == "average") {
            if (name == "average" && numbers.empty()) {
                throw std::domain_error("average cannot be computed for an empty array");
            }
            const double total = std::accumulate(numbers.begin(), numbers.end(), 0.0);
            return name == "sum" ? total : total / static_cast<double>(numbers.size());
        }
        if (name == "min" || name == "max") {
            if (numbers.empty()) {
                throw std::domain_error(name + " cannot be computed for an empty array");
            }
            const auto selected = name == "min"
                ? std::min_element(numbers.begin(), numbers.end())
                : std::max_element(numbers.begin(), numbers.end());
            return *selected;
        }
        if (name == "reverse") {
            std::vector<RuntimeValue> reversed = items.elements;
            std::reverse(reversed.begin(), reversed.end());
            return managedHeap().makeArray(std::move(reversed));
        }
        if (name == "sort") {
            std::vector<RuntimeValue> sorted = items.elements;
            std::stable_sort(sorted.begin(), sorted.end(),
                [](const RuntimeValue& left, const RuntimeValue& right) {
                    return std::get<double>(left) < std::get<double>(right);
                });
            return managedHeap().makeArray(std::move(sorted));
        }
        if (name == "unique") {
            std::vector<RuntimeValue> unique;
            unique.reserve(items.elements.size());
            for (const RuntimeValue& item : items.elements) {
                if (std::none_of(unique.begin(), unique.end(),
                    [&item](const RuntimeValue& existing) {
                        return std::get<double>(existing) == std::get<double>(item);
                    })) {
                    unique.push_back(item);
                }
            }
            return managedHeap().makeArray(std::move(unique));
        }
    }
    if (operation.rfind("random_", 0) == 0) {
        const std::string name = operation.substr(7);
        if (name == "boolean") {
            if (count != 0) failArity();
            return zplus::stdlib::randomBoolean();
        }
        if (name == "seed") {
            if (count != 1) failArity();
            const std::int64_t seed = standardInteger(value(0), "random seed");
            if (seed < 0) throw std::invalid_argument("random seed must be non-negative");
            zplus::stdlib::randomSeed(static_cast<std::uint64_t>(seed));
            return false;
        }
        if (name == "integer" || name == "number") {
            if (count != 2) failArity();
            if (name == "integer") {
                return static_cast<double>(zplus::stdlib::randomInteger(
                    standardInteger(value(0), "random minimum"),
                    standardInteger(value(1), "random maximum")));
            }
            return zplus::stdlib::randomNumber(number(0), number(1));
        }
        if (count != 1) failArity();
        RuntimeArray& items = array(0);
        if (items.elements.empty()) {
            throw std::out_of_range(name + " cannot be used with an empty array");
        }
        if (name == "choice") {
            const auto index = static_cast<std::size_t>(
                zplus::stdlib::randomInteger(
                    0, static_cast<std::int64_t>(items.elements.size() - 1)));
            if (!isNumber(items.elements[index])) {
                throw std::invalid_argument("random.choice currently requires number[]");
            }
            return items.elements[index];
        }
        if (name == "shuffle") {
            for (std::size_t index = items.elements.size(); index > 1; --index) {
                const std::size_t selected = static_cast<std::size_t>(
                    zplus::stdlib::randomInteger(
                        0, static_cast<std::int64_t>(index - 1)));
                std::swap(items.elements[index - 1], items.elements[selected]);
            }
            return std::get<RuntimeArrayPtr>(value(0));
        }
    }
    if (operation.rfind("path_", 0) == 0) {
        const std::string name = operation.substr(5);
        if (name == "join") {
            if (count != 2) failArity();
            return managedHeap().makeString(zplus::stdlib::pathJoin(text(0), text(1)));
        }
        if (count != 1) failArity();
        const std::string result = zplus::stdlib::pathUnary(name, text(0));
        return name == "isAbsolute"
            ? RuntimeValue{result == "true"}
            : RuntimeValue{managedHeap().makeString(result)};
    }
    if (operation.rfind("file_", 0) == 0) {
        const std::string name = operation.substr(5);
        if (name == "readLines") {
            if (count != 1) failArity();
            const auto lines = zplus::stdlib::fileReadLines(text(0));
            std::vector<RuntimeValue> values;
            values.reserve(lines.size());
            ManagedHeap& heap = managedHeap();
            for (const auto& line : lines) {
                values.emplace_back(heap.makeString(
                    line, std::span<const RuntimeValue>(values)));
            }
            return heap.makeArray(std::move(values));
        }
        if (name == "writeLines") {
            if (count != 2) failArity();
            RuntimeArray& lines = array(1);
            std::vector<std::string> contents;
            contents.reserve(lines.elements.size());
            for (const RuntimeValue& line : lines.elements) {
                if (!isString(line)) {
                    throw std::invalid_argument("writeLines expects an array of strings");
                }
                contents.push_back(stringValue(line));
            }
            zplus::stdlib::fileWriteLines(text(0), contents);
            return false;
        }
        if (name == "write" || name == "append") {
            if (count != 2) failArity();
            zplus::stdlib::fileWrite(text(0), text(1), name == "append");
            return false;
        }
        if (name == "copyFile" || name == "moveFile") {
            if (count != 3) failArity();
            RuntimeValue overwrite = value(2);
            if (!std::holds_alternative<bool>(overwrite)) {
                throw std::invalid_argument(callee + " argument 3 must be a boolean");
            }
            return name == "copyFile"
                ? zplus::installer::copyFile(
                    text(0), text(1), std::get<bool>(overwrite))
                : zplus::installer::moveFile(
                    text(0), text(1), std::get<bool>(overwrite));
        }
        if (name == "removeEmptyDirectory") {
            if (count != 1) failArity();
            return zplus::installer::removeEmptyDirectory(text(0));
        }
        if (name == "scheduleDeleteOnReboot") {
            if (count != 1) failArity();
            return zplus::installer::scheduleFileRemovalOnReboot(text(0));
        }
        if (count != 1) failArity();
        if (name == "read") return managedHeap().makeString(zplus::stdlib::fileRead(text(0)));
        if (name == "exists") return zplus::stdlib::fileExists(text(0));
        if (name == "delete") return zplus::stdlib::fileDelete(text(0));
        if (name == "createDirectory") return zplus::stdlib::fileCreateDirectory(text(0));
        if (name == "isDirectory") return zplus::stdlib::fileIsDirectory(text(0));
        if (name == "size") return static_cast<double>(zplus::stdlib::fileSize(text(0)));
        if (name == "listDirectory") {
            const auto files = zplus::stdlib::fileListDirectory(text(0));
            std::vector<RuntimeValue> values;
            values.reserve(files.size());
            ManagedHeap& heap = managedHeap();
            for (const auto& entry : files) {
                values.emplace_back(heap.makeString(
                    entry, std::span<const RuntimeValue>(values)));
            }
            return heap.makeArray(std::move(values));
        }
    }
    if (operation == "crypto_sha256File") {
        if (count != 1) failArity();
        return managedHeap().makeString(zplus::installer::sha256File(text(0)));
    }
    if (operation == "process_run") {
        if (count != 4) failArity();
        RuntimeArray& arguments = array(1);
        std::vector<std::string> strings;
        strings.reserve(arguments.elements.size());
        for (const RuntimeValue& argument : arguments.elements) {
            if (!isString(argument)) {
                throw std::invalid_argument(callee + " arguments must contain only strings");
            }
            strings.push_back(stringValue(argument));
        }
        return managedHeap().makeString(zplus::installer::runProcess(
            text(0), strings, text(2),
            standardInteger(value(3), "process timeout")));
    }
    if (operation.rfind("system_", 0) == 0) {
        const std::string name = operation.substr(7);
        if (name == "platform" || name == "architecture" ||
            name == "osVersion" || name == "executablePath") {
            if (count != 0) failArity();
            if (name == "platform") {
                return managedHeap().makeString(zplus::installer::platformName());
            }
            if (name == "architecture") {
                return managedHeap().makeString(zplus::installer::architecture());
            }
            if (name == "osVersion") {
                return managedHeap().makeString(zplus::installer::operatingSystemVersion());
            }
            return managedHeap().makeString(zplus::installer::executablePath());
        }
        if (name == "availableSpace") {
            if (count != 1) failArity();
            return static_cast<double>(zplus::installer::availableSpace(text(0)));
        }
        if (name == "selectFolder") {
            if (count != 2) failArity();
            return managedHeap().makeString(
                zplus::installer::selectFolder(text(0), text(1)));
        }
        if (name == "messageBox") {
            if (count != 4) failArity();
            return static_cast<double>(zplus::installer::messageBox(
                text(0), text(1), text(2), text(3)));
        }
        if (name == "createShortcut") {
            if (count != 4) failArity();
            return zplus::installer::createShortcut(
                text(0), text(1), text(2), text(3));
        }
        if (name == "shortcutTarget" || name == "shortcutArguments") {
            if (count != 1) failArity();
            return managedHeap().makeString(name == "shortcutTarget"
                ? zplus::installer::shortcutTarget(text(0))
                : zplus::installer::shortcutArguments(text(0)));
        }
        if (name == "removeShortcutIfMatches") {
            if (count != 3) failArity();
            return zplus::installer::removeShortcutIfMatches(
                text(0), text(1), text(2));
        }
    }
    if (operation == "registry_read") {
        if (count != 2) failArity();
        return managedHeap().makeString(
            zplus::installer::registryRead(text(0), text(1)));
    }
    if (operation == "registry_valueKind") {
        if (count != 2) failArity();
        return managedHeap().makeString(
            zplus::installer::registryValueKind(text(0), text(1)));
    }
    if (operation == "registry_write") {
        if (count != 4) failArity();
        return zplus::installer::registryWrite(
            text(0), text(1), text(2), text(3));
    }
    if (operation == "registry_deleteValue") {
        if (count != 2) failArity();
        return zplus::installer::registryDeleteValue(text(0), text(1));
    }
    if (operation.rfind("env_", 0) == 0) {
        const std::string name = operation.substr(4);
        if (name == "homeDirectory" || name == "currentDirectory") {
            if (count != 0) failArity();
            const std::string result = name == "homeDirectory"
                ? zplus::stdlib::homeDirectory()
                : zplus::stdlib::currentDirectory();
            return managedHeap().makeString(result);
        }
        if (name == "set") {
            if (count != 2) failArity();
            zplus::stdlib::environmentSet(text(0), text(1));
            return false;
        }
        if (count != 1) failArity();
        if (name == "get") return managedHeap().makeString(zplus::stdlib::environmentGet(text(0)));
        if (name == "exists") return zplus::stdlib::environmentExists(text(0));
    }
    if (operation.rfind("time_", 0) == 0) {
        const std::string name = operation.substr(5);
        if (name == "now") {
            if (count != 0) failArity();
            return zplus::stdlib::timeNow();
        }
        if (name == "monotonic") {
            if (count != 0) failArity();
            return zplus::stdlib::timeMonotonic();
        }
        if (name == "elapsedSince") {
            if (count != 1) failArity();
            return zplus::stdlib::timeElapsedSince(number(0));
        }
        if (name == "format" || name == "parse") {
            if (count != 2) failArity();
            if (name == "format") {
                return managedHeap().makeString(zplus::stdlib::timeFormat(number(0), text(1)));
            }
            return zplus::stdlib::timeParse(text(0), text(1));
        }
        if (name == "sleep") {
            if (count != 1) failArity();
            zplus::stdlib::timeSleep(standardInteger(value(0), "sleep duration"));
            return false;
        }
        if (count != 1) failArity();
        return zplus::stdlib::timePart(name, number(0));
    }
    if (operation.rfind("args_", 0) == 0) {
        const std::string name = operation.substr(5);
        const auto& arguments = zplus::stdlib::processArguments();
        if (name == "count") {
            if (count != 0) failArity();
            return static_cast<double>(arguments.size());
        }
        if (name == "get") {
            if (count != 1) failArity();
            const std::int64_t index = standardInteger(value(0), "argument index");
            if (index < 0 || static_cast<std::uint64_t>(index) >= arguments.size()) {
                throw std::out_of_range("command-line argument index is out of range");
            }
            return managedHeap().makeString(arguments[static_cast<std::size_t>(index)]);
        }
        if (name == "has") {
            if (count != 1) failArity();
            return std::find(arguments.begin(), arguments.end(), text(0)) != arguments.end();
        }
        if (name == "all") {
            if (count != 0) failArity();
            std::vector<RuntimeValue> values;
            values.reserve(arguments.size());
            ManagedHeap& heap = managedHeap();
            for (const std::string& argument : arguments) {
                values.emplace_back(heap.makeString(
                    argument, std::span<const RuntimeValue>(values)));
            }
            return heap.makeArray(std::move(values));
        }
    }
    if (operation.rfind("log_", 0) == 0) {
        const std::string name = operation.substr(4);
        if (name == "setLevel" || name == "setOutput") {
            if (count != 1) failArity();
            if (name == "setLevel") zplus::stdlib::logSetLevel(text(0));
            else zplus::stdlib::logSetOutput(text(0));
            return false;
        }
        if (count != 1) failArity();
        zplus::stdlib::logWrite(name, text(0));
        return false;
    }
    throw std::runtime_error("unsupported standard-library operation '" + operation + "'");
}

static std::vector<RuntimeValue> graphicsArguments(
    const zplus::ir::Instruction& instruction,
    const Environment& environment,
    std::size_t expected
) {
    if (instruction.operands.size() != expected + 1) {
        throw std::runtime_error(
            instruction.operands.empty() ? "graphics call has no callee" :
                valueToString(resolveValue(instruction.operands[0], environment)) +
                " expects " + std::to_string(expected) + " arguments"
        );
    }

    std::vector<RuntimeValue> arguments;
    arguments.reserve(expected);
    for (std::size_t i = 1; i < instruction.operands.size(); ++i) {
        arguments.push_back(resolveValue(instruction.operands[i], environment));
    }
    return arguments;
}

static int graphicsInteger(const RuntimeValue& value, const std::string& argumentName) {
    const double number = toNumber(value);
    if (!std::isfinite(number) || std::floor(number) != number ||
        number < static_cast<double>(std::numeric_limits<int>::min()) ||
        number > static_cast<double>(std::numeric_limits<int>::max())) {
        throw std::runtime_error(argumentName + " must be a finite integer");
    }
    return static_cast<int>(number);
}

static zplus::graphics::Framebuffer& checkedGraphicsFramebuffer(int handle) {
    const auto found = graphicsFramebuffers().find(handle);
    if (handle <= 0 || found == graphicsFramebuffers().end()) {
        throw std::runtime_error("invalid or destroyed framebuffer handle");
    }
    return *found->second;
}

static std::string graphicsColorText(zplus::graphics::Color color) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result = "#00000000";
    const std::uint8_t channels[] = {
        color.red, color.green, color.blue, color.alpha};
    for (std::size_t channel = 0; channel < 4; ++channel) {
        result[1 + channel * 2] = digits[channels[channel] >> 4];
        result[2 + channel * 2] = digits[channels[channel] & 15];
    }
    return result;
}

static std::uint8_t& graphicsColorByte(
    zplus::graphics::Color& color, std::size_t channel
) {
    switch (channel) {
    case 0: return color.red;
    case 1: return color.green;
    case 2: return color.blue;
    default: return color.alpha;
    }
}

static RuntimeValue executeGraphicsBuiltin(
    const std::string& callee,
    const zplus::ir::Instruction& instruction,
    const Environment& environment
) {
    using zplus::graphics::Application;
    using zplus::graphics::Event;
    using zplus::graphics::parseColor;

    if (callee == "__zgraphics_numberText") {
        const auto args = graphicsArguments(instruction, environment, 1);
        return valueToString(args[0]);
    }

    if (callee == "__zgraphics_framebufferCreate") {
        const auto args = graphicsArguments(instruction, environment, 3);
        int& next = nextGraphicsFramebufferHandle();
        if (next <= 0 || next == std::numeric_limits<int>::max()) {
            throw std::runtime_error("framebuffer handle space exhausted");
        }
        const int handle = next++;
        auto framebuffer = std::make_unique<zplus::graphics::Framebuffer>(
            graphicsInteger(args[0], "width"),
            graphicsInteger(args[1], "height"),
            parseColor(valueToString(args[2])));
        graphicsFramebuffers().emplace(handle, std::move(framebuffer));
        return static_cast<double>(handle);
    }

    if (callee == "__zgraphics_framebufferDestroy") {
        const auto args = graphicsArguments(instruction, environment, 1);
        const int handle = graphicsInteger(args[0], "framebuffer");
        return graphicsFramebuffers().erase(handle) != 0;
    }

    if (callee == "__zgraphics_framebufferWidth" ||
        callee == "__zgraphics_framebufferHeight" ||
        callee == "__zgraphics_framebufferByteLength") {
        const auto args = graphicsArguments(instruction, environment, 1);
        const auto& framebuffer = checkedGraphicsFramebuffer(
            graphicsInteger(args[0], "framebuffer"));
        if (callee == "__zgraphics_framebufferWidth") {
            return static_cast<double>(framebuffer.width());
        }
        if (callee == "__zgraphics_framebufferHeight") {
            return static_cast<double>(framebuffer.height());
        }
        return static_cast<double>(framebuffer.size() * 4);
    }

    if (callee == "__zgraphics_framebufferSetPixel" ||
        callee == "__zgraphics_framebufferGetPixel") {
        const bool write = callee == "__zgraphics_framebufferSetPixel";
        const auto args = graphicsArguments(instruction, environment, write ? 4 : 3);
        auto& framebuffer = checkedGraphicsFramebuffer(
            graphicsInteger(args[0], "framebuffer"));
        const int x = graphicsInteger(args[1], "x");
        const int y = graphicsInteger(args[2], "y");
        if (write) {
            return framebuffer.setPixel(x, y, parseColor(valueToString(args[3])));
        }
        return graphicsColorText(framebuffer.pixel(x, y));
    }

    if (callee == "__zgraphics_framebufferClear") {
        const auto args = graphicsArguments(instruction, environment, 2);
        checkedGraphicsFramebuffer(graphicsInteger(args[0], "framebuffer"))
            .clear(parseColor(valueToString(args[1])));
        return false;
    }

    if (callee == "__zgraphics_framebufferDrawLine" ||
        callee == "__zgraphics_framebufferDrawRectangle" ||
        callee == "__zgraphics_framebufferDrawCircle" ||
        callee == "__zgraphics_framebufferDrawEllipse") {
        auto args = graphicsArguments(instruction, environment,
            callee == "__zgraphics_framebufferDrawLine" ? 7 :
            callee == "__zgraphics_framebufferDrawRectangle" ? 8 :
            callee == "__zgraphics_framebufferDrawCircle" ? 7 : 8);
        auto& framebuffer = checkedGraphicsFramebuffer(
            graphicsInteger(args[0], "framebuffer"));
        const auto drawColor = parseColor(valueToString(
            args[callee == "__zgraphics_framebufferDrawCircle" ? 4 :
                 callee == "__zgraphics_framebufferDrawEllipse" ? 5 :
                 callee == "__zgraphics_framebufferDrawRectangle" ? 5 : 5]));
        if (callee == "__zgraphics_framebufferDrawLine") {
            framebuffer.drawLine(
                graphicsInteger(args[1], "x1"), graphicsInteger(args[2], "y1"),
                graphicsInteger(args[3], "x2"), graphicsInteger(args[4], "y2"),
                drawColor, graphicsInteger(args[6], "thickness"));
        } else if (callee == "__zgraphics_framebufferDrawRectangle") {
            framebuffer.drawRectangle(
                graphicsInteger(args[1], "x"), graphicsInteger(args[2], "y"),
                graphicsInteger(args[3], "width"), graphicsInteger(args[4], "height"),
                drawColor, toBool(args[6]), graphicsInteger(args[7], "thickness"));
        } else if (callee == "__zgraphics_framebufferDrawCircle") {
            framebuffer.drawCircle(
                graphicsInteger(args[1], "x"), graphicsInteger(args[2], "y"),
                graphicsInteger(args[3], "radius"), drawColor, toBool(args[5]),
                graphicsInteger(args[6], "thickness"));
        } else {
            framebuffer.drawEllipse(
                graphicsInteger(args[1], "x"), graphicsInteger(args[2], "y"),
                graphicsInteger(args[3], "radiusX"), graphicsInteger(args[4], "radiusY"),
                drawColor, toBool(args[6]), graphicsInteger(args[7], "thickness"));
        }
        return false;
    }

    if (callee == "__zgraphics_framebufferReadByte" ||
        callee == "__zgraphics_framebufferWriteByte") {
        const bool write = callee == "__zgraphics_framebufferWriteByte";
        const auto args = graphicsArguments(instruction, environment, write ? 3 : 2);
        auto& framebuffer = checkedGraphicsFramebuffer(
            graphicsInteger(args[0], "framebuffer"));
        const int index = graphicsInteger(args[1], "byte index");
        if (index < 0 || static_cast<std::size_t>(index) >= framebuffer.size() * 4) {
            throw std::out_of_range("framebuffer byte index is outside the buffer");
        }
        const std::size_t pixelIndex = static_cast<std::size_t>(index) / 4;
        const std::size_t channel = static_cast<std::size_t>(index) % 4;
        auto pixels = framebuffer.pixels();
        auto& byte = graphicsColorByte(pixels[pixelIndex], channel);
        if (write) {
            const int value = graphicsInteger(args[2], "byte value");
            if (value < 0 || value > 255) {
                throw std::out_of_range("framebuffer byte value must be between 0 and 255");
            }
            byte = static_cast<std::uint8_t>(value);
            return false;
        }
        return static_cast<double>(byte);
    }

    if (callee == "__zgraphics_framebufferPresent") {
        const auto args = graphicsArguments(instruction, environment, 2);
        const int window = graphicsInteger(args[0], "window");
        const auto& framebuffer = checkedGraphicsFramebuffer(
            graphicsInteger(args[1], "framebuffer"));
        graphicsApplication().drawFramebuffer(window, framebuffer);
        return false;
    }

    Application& app = graphicsApplication();

    if (callee == "__zgraphics_createWindow") {
        const auto args = graphicsArguments(instruction, environment, 3);
        return static_cast<double>(app.createWindow(
            valueToString(args[0]), graphicsInteger(args[1], "width"),
            graphicsInteger(args[2], "height")));
    }

    if (callee == "__zgraphics_setPosition") {
        const auto args = graphicsArguments(instruction, environment, 3);
        app.setPosition(graphicsInteger(args[0], "window"), graphicsInteger(args[1], "x"),
                        graphicsInteger(args[2], "y"));
        return false;
    }

    if (callee == "__zgraphics_resize") {
        const auto args = graphicsArguments(instruction, environment, 3);
        app.resize(graphicsInteger(args[0], "window"), graphicsInteger(args[1], "width"),
                   graphicsInteger(args[2], "height"));
        return false;
    }

    if (callee == "__zgraphics_isOpen") {
        const auto args = graphicsArguments(instruction, environment, 1);
        return app.isOpen(graphicsInteger(args[0], "window"));
    }

    if (callee == "__zgraphics_update") {
        const auto args = graphicsArguments(instruction, environment, 1);
        app.update(graphicsInteger(args[0], "window"));
        return false;
    }

    if (callee == "__zgraphics_setTargetFPS") {
        const auto args = graphicsArguments(instruction, environment, 2);
        app.setTargetFPS(graphicsInteger(args[0], "window"),
                         graphicsInteger(args[1], "fps"));
        return false;
    }

    if (callee == "__zgraphics_deltaTimeMs" ||
        callee == "__zgraphics_framesPerSecond" ||
        callee == "__zgraphics_mouseX" || callee == "__zgraphics_mouseY") {
        const auto args = graphicsArguments(instruction, environment, 1);
        const int window = graphicsInteger(args[0], "window");
        if (callee == "__zgraphics_deltaTimeMs") return static_cast<double>(app.deltaTimeMs(window));
        if (callee == "__zgraphics_framesPerSecond") {
            return static_cast<double>(app.framesPerSecond(window));
        }
        if (callee == "__zgraphics_mouseX") return static_cast<double>(app.mouseX(window));
        return static_cast<double>(app.mouseY(window));
    }

    if (callee == "__zgraphics_keyDown" || callee == "__zgraphics_keyPressed" ||
        callee == "__zgraphics_keyReleased" ||
        callee == "__zgraphics_mouseButtonDown" ||
        callee == "__zgraphics_mouseButtonPressed" ||
        callee == "__zgraphics_mouseButtonReleased") {
        const auto args = graphicsArguments(instruction, environment, 2);
        const int window = graphicsInteger(args[0], "window");
        const int code = graphicsInteger(args[1],
            callee.rfind("__zgraphics_key", 0) == 0 ? "key" : "button");
        if (callee == "__zgraphics_keyDown") return app.keyDown(window, code);
        if (callee == "__zgraphics_keyPressed") return app.keyPressed(window, code);
        if (callee == "__zgraphics_keyReleased") return app.keyReleased(window, code);
        if (callee == "__zgraphics_mouseButtonDown") return app.mouseButtonDown(window, code);
        if (callee == "__zgraphics_mouseButtonPressed") return app.mouseButtonPressed(window, code);
        return app.mouseButtonReleased(window, code);
    }

    if (callee == "__zgraphics_setTitle") {
        const auto args = graphicsArguments(instruction, environment, 2);
        app.setTitle(graphicsInteger(args[0], "window"), valueToString(args[1]));
    } else if (callee == "__zgraphics_setBackground") {
        const auto args = graphicsArguments(instruction, environment, 2);
        app.setBackground(graphicsInteger(args[0], "window"), parseColor(valueToString(args[1])));
    } else if (callee == "__zgraphics_show" || callee == "__zgraphics_hide" ||
               callee == "__zgraphics_minimize" || callee == "__zgraphics_maximize" ||
               callee == "__zgraphics_restore" || callee == "__zgraphics_focus" ||
               callee == "__zgraphics_close" || callee == "__zgraphics_run" ||
               callee == "__zgraphics_clear" || callee == "__zgraphics_pollEvent" ||
               callee == "__zgraphics_waitEvent" ||
               callee == "__zgraphics_eventX" || callee == "__zgraphics_eventY" ||
               callee == "__zgraphics_eventKey" ||
               callee == "__zgraphics_eventText") {
        const auto args = graphicsArguments(instruction, environment, 1);
        const int window = graphicsInteger(args[0], "window");
        if (callee == "__zgraphics_show") app.show(window);
        else if (callee == "__zgraphics_hide") app.hide(window);
        else if (callee == "__zgraphics_minimize") app.minimize(window);
        else if (callee == "__zgraphics_maximize") app.maximize(window);
        else if (callee == "__zgraphics_restore") app.restore(window);
        else if (callee == "__zgraphics_focus") app.focus(window);
        else if (callee == "__zgraphics_close") app.close(window);
        else if (callee == "__zgraphics_run") return static_cast<double>(app.run(window));
        else if (callee == "__zgraphics_clear") app.clear(window);
        else if (callee == "__zgraphics_pollEvent") {
            Event event = app.pollEvent(window);
            graphicsEvents()[window] = event;
            return static_cast<double>(static_cast<int>(event.type));
        } else if (callee == "__zgraphics_waitEvent") {
            Event event = app.waitEvent(window);
            graphicsEvents()[window] = event;
            return static_cast<double>(static_cast<int>(event.type));
        } else {
            const auto found = graphicsEvents().find(window);
            if (found == graphicsEvents().end()) {
                throw std::runtime_error("pollEvent must be called before reading event details");
            }
            if (callee == "__zgraphics_eventX") return static_cast<double>(found->second.x);
            if (callee == "__zgraphics_eventY") return static_cast<double>(found->second.y);
            if (callee == "__zgraphics_eventKey") return static_cast<double>(found->second.key);
            return found->second.text;
        }
    } else if (callee == "__zgraphics_drawText") {
        const auto args = graphicsArguments(instruction, environment, 6);
        app.drawText(graphicsInteger(args[0], "window"), valueToString(args[1]),
                     graphicsInteger(args[2], "x"), graphicsInteger(args[3], "y"),
                     parseColor(valueToString(args[4])), graphicsInteger(args[5], "size"));
    } else if (callee == "__zgraphics_drawImage") {
        const auto args = graphicsArguments(instruction, environment, 6);
        app.drawImage(graphicsInteger(args[0], "window"), valueToString(args[1]),
                      graphicsInteger(args[2], "x"), graphicsInteger(args[3], "y"),
                      graphicsInteger(args[4], "width"), graphicsInteger(args[5], "height"));
    } else if (callee == "__zgraphics_drawLine") {
        const auto args = graphicsArguments(instruction, environment, 7);
        app.drawLine(graphicsInteger(args[0], "window"), graphicsInteger(args[1], "x1"),
                     graphicsInteger(args[2], "y1"), graphicsInteger(args[3], "x2"),
                     graphicsInteger(args[4], "y2"), parseColor(valueToString(args[5])),
                     graphicsInteger(args[6], "thickness"));
    } else if (callee == "__zgraphics_drawRectangle") {
        const auto args = graphicsArguments(instruction, environment, 8);
        app.drawRectangle(graphicsInteger(args[0], "window"), graphicsInteger(args[1], "x"),
                          graphicsInteger(args[2], "y"), graphicsInteger(args[3], "width"),
                          graphicsInteger(args[4], "height"), parseColor(valueToString(args[5])),
                          toBool(args[6]), graphicsInteger(args[7], "thickness"));
    } else if (callee == "__zgraphics_drawCircle") {
        const auto args = graphicsArguments(instruction, environment, 7);
        app.drawCircle(graphicsInteger(args[0], "window"), graphicsInteger(args[1], "x"),
                       graphicsInteger(args[2], "y"), graphicsInteger(args[3], "radius"),
                       parseColor(valueToString(args[4])), toBool(args[5]),
                       graphicsInteger(args[6], "thickness"));
    } else if (callee == "__zgraphics_drawEllipse") {
        const auto args = graphicsArguments(instruction, environment, 8);
        app.drawEllipse(graphicsInteger(args[0], "window"), graphicsInteger(args[1], "x"),
                        graphicsInteger(args[2], "y"), graphicsInteger(args[3], "radiusX"),
                        graphicsInteger(args[4], "radiusY"), parseColor(valueToString(args[5])),
                        toBool(args[6]), graphicsInteger(args[7], "thickness"));
    } else {
        throw std::runtime_error("unknown ZGraphics runtime function '" + callee + "'");
    }
    return false;
}


static RuntimeValue executeCall(
    const zplus::ir::Module& module,
    const zplus::ir::Instruction& instruction,
    Environment& environment
) {

    if (instruction.operands.empty()) {

        throw std::runtime_error(
            "call instruction has no callee"
        );
    }


    const zplus::ir::Function* function = nullptr;
    std::string dynamicCallee;
    const std::string* callee = nullptr;
    std::vector<RuntimeValue> closureCaptures;
    if (instruction.calleeFunctionIndex != zplus::ir::kInvalidFunctionIndex) {
        if (instruction.calleeFunctionIndex >= module.functions.size()) {
            throw std::runtime_error("call instruction has an invalid function index");
        }
        function = &module.functions[instruction.calleeFunctionIndex];
        callee = &function->name;
    } else {
        const RuntimeValue calleeValue =
            resolveValue(instruction.operands[0], environment);
        if (isNull(calleeValue)) {
            throw std::runtime_error("cannot call a null function pointer");
        }
        if (isFunction(calleeValue)) {
            dynamicCallee =
                std::get<RuntimeFunctionPtr>(calleeValue)->name;
        } else if (isClosure(calleeValue)) {
            RuntimeClosurePtr closure =
                std::get<RuntimeClosurePtr>(calleeValue);
            dynamicCallee = closure->functionName;
            closureCaptures = closure->captures;
        } else {
            dynamicCallee = valueToString(calleeValue);
        }
        callee = &dynamicCallee;
    }

    if (!function &&
        (*callee == "__zp_ptr_to_usize" ||
         *callee == "__zp_ptr_from_usize")) {
        if (instruction.operands.size() != 2) {
            throw std::runtime_error(
                "pointer conversion builtin requires one argument");
        }
        const RuntimeValue source =
            resolveValue(instruction.operands[1], environment);
        if (*callee == "__zp_ptr_from_usize") {
            return RuntimePointer{rawPointerAddress(source), 0};
        }
        return makeFixedInteger(
            rawPointerAddress(source), zplus::semantic::TypeKind::USize);
    }

    if (!function && callee->rfind("__zp_atomic_", 0) == 0) {
        std::vector<RuntimeValue> arguments;
        arguments.reserve(instruction.operands.size() - 1);
        for (std::size_t index = 1; index < instruction.operands.size(); ++index) {
            arguments.push_back(resolveValue(instruction.operands[index], environment));
        }
        const std::size_t expected =
            *callee == "__zp_atomic_load_u64" ? 2 :
            *callee == "__zp_atomic_store_u64" ||
            *callee == "__zp_atomic_exchange_u64" ||
            *callee == "__zp_atomic_fetch_add_u64" ||
            *callee == "__zp_atomic_fetch_sub_u64" ||
            *callee == "__zp_atomic_fetch_and_u64" ||
            *callee == "__zp_atomic_fetch_or_u64" ||
            *callee == "__zp_atomic_fetch_xor_u64" ? 3 :
            *callee == "__zp_atomic_compare_exchange_u64" ? 5 : 0;
        if (expected == 0 || arguments.size() != expected) {
            throw std::runtime_error("invalid argument count for atomic builtin '" +
                                     *callee + "'");
        }
        return executeAtomicBuiltin(*callee, arguments);
    }

    if (!function && (*callee == "__zp_memcpy" ||
                      *callee == "__zp_memmove" ||
                      *callee == "__zp_memset" ||
                      *callee == "__zp_memcmp")) {
        if (instruction.operands.size() != 4) {
            throw std::runtime_error("memory intrinsic expects three arguments");
        }
        std::vector<RuntimeValue> arguments;
        arguments.reserve(3);
        for (std::size_t index = 1; index < instruction.operands.size(); ++index) {
            arguments.push_back(resolveValue(instruction.operands[index], environment));
        }
        return executeMemoryIntrinsic(*callee, arguments);
    }

    if (!function && (*callee == "__zp_raw_alloc" ||
                      *callee == "__zp_raw_free" ||
                      *callee == "__zp_raw_realloc" ||
                      *callee == "__zp_raw_aligned_alloc")) {
        const std::size_t argumentCount = instruction.operands.size() - 1;
        const std::size_t expected = *callee == "__zp_raw_alloc" ? 1 :
            *callee == "__zp_raw_free" ? 1 :
            *callee == "__zp_raw_realloc" ? 2 : 2;
        if (argumentCount != expected) {
            throw std::runtime_error("invalid argument count for raw memory builtin '" +
                                     *callee + "'");
        }
        std::vector<RuntimeValue> arguments;
        arguments.reserve(argumentCount);
        for (std::size_t index = 1; index < instruction.operands.size(); ++index) {
            arguments.push_back(resolveValue(instruction.operands[index], environment));
        }
        if (*callee == "__zp_raw_free") {
            if (!isNull(arguments[0])) {
                runtimePointerTable.freeRaw(
                    memoryAddress(arguments[0], "raw_free pointer"));
            }
            return false;
        }
        try {
            if (*callee == "__zp_raw_alloc") {
                const std::size_t size = memoryLength(arguments[0]);
                return RuntimePointer{
                    runtimePointerTable.allocateRaw(size, alignof(std::max_align_t)), 0};
            }
            if (*callee == "__zp_raw_realloc") {
                if (isNull(arguments[0])) {
                    return RuntimePointer{runtimePointerTable.allocateRaw(
                        memoryLength(arguments[1]), alignof(std::max_align_t)), 0};
                }
                const std::uintptr_t address = memoryAddress(arguments[0], "raw_realloc pointer");
                return RuntimePointer{
                    runtimePointerTable.reallocateRaw(address, memoryLength(arguments[1])), 0};
            }
            const std::size_t alignment = memoryLength(arguments[0]);
            const std::size_t size = memoryLength(arguments[1]);
            if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
                throw std::invalid_argument(
                    "aligned allocation alignment must be a positive power of two");
            }
            return RuntimePointer{runtimePointerTable.allocateRaw(size, alignment), 0};
        } catch (const std::bad_alloc&) {
            return RuntimePointer{0, 0};
        }
    }

    if (!function) {
        if (const auto* builtin = module.builtinRegistry.find(*callee)) {
            if (!builtin->interpreterAvailable) {
                throw std::runtime_error(
                    "builtin '" + *callee + "' is unavailable in the interpreter");
            }
            const std::size_t argumentCount = instruction.operands.size() - 1;
            const std::size_t parameterCount =
                builtin->signature.parameters.size();
            if (argumentCount < builtin->minimumArgumentCount() ||
                (!builtin->variadic && argumentCount > parameterCount)) {
                throw std::runtime_error(
                    "invalid IR call to builtin '" + *callee + "'");
            }
        }
    }

    if (!function && callee->rfind("__zgraphics_", 0) == 0) {
        return executeGraphicsBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zmemory_", 0) == 0) {
        return executeMemoryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zstdlib_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zaudio_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zphysics_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zjson_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zhttp_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zweb_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zsqlite_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }
    if (!function && callee->rfind("__zdata_", 0) == 0) {
        return executeStandardLibraryBuiltin(*callee, instruction, environment);
    }


    if (!function && (
        *callee == "say" ||
        *callee == "println")
    ) {

        return builtinSay(
            instruction,
            environment
        );
    }


    if (!function && (
        *callee == "printz" ||
        *callee == "printm" ||
        *callee == "print")
    ) {

        return builtinPrint(
            instruction,
            environment
        );
    }

    if (!function && *callee == "string") {
        if (instruction.operands.size() != 2) {
            throw std::runtime_error("string expects exactly one argument");
        }
        RuntimeValue value = resolveValue(instruction.operands[1], environment);
        if (!isString(value)) {
            throw std::invalid_argument("string expects a string");
        }
        return value;
    }

    if (!function && (
        *callee == "read" ||
        *callee == "read_number" ||
        *callee == "read_integer" ||
        *callee == "read_boolean")) {
        if (instruction.operands.size() > 2) {
            throw std::runtime_error(*callee + " expects at most one prompt argument");
        }
        zplus::runtime::input::ensureUtf8ConsoleInput();
        std::string_view prompt;
        RuntimeValue promptStorage;
        if (instruction.operands.size() == 2) {
            promptStorage = resolveValue(instruction.operands[1], environment);
            if (!isString(promptStorage)) {
                throw std::invalid_argument(*callee + " prompt must be a string");
            }
            prompt = stringValue(promptStorage);
        }
        zplus::runtime::input::writePrompt(std::cout, prompt);

        if (*callee == "read") {
            switch (instruction.resultType.kind) {
                case zplus::semantic::TypeKind::String: {
                    const std::optional<std::string> line =
                        zplus::runtime::input::readLine(std::cin);
                    return managedHeap().makeString(
                        line ? *line : std::string{});
                }
                case zplus::semantic::TypeKind::Int:
                    return zplus::runtime::input::parseInt64(
                        zplus::runtime::input::readRequiredLine(
                            std::cin, "read<int>"));
                case zplus::semantic::TypeKind::Number:
                    return zplus::runtime::input::parseNumber(
                        zplus::runtime::input::readRequiredLine(
                            std::cin, "read<number>"),
                        "read<number>");
                case zplus::semantic::TypeKind::Boolean:
                    return zplus::runtime::input::parseBoolean(
                        zplus::runtime::input::readRequiredLine(
                            std::cin, "read<bool>"),
                        "read<bool>");
                default:
                    throw std::runtime_error(
                        "read<T> received an unsupported result type");
            }
        }
        if (*callee == "read_number") {
            return zplus::runtime::input::parseNumber(
                zplus::runtime::input::readRequiredLine(std::cin, "read_number"));
        }
        if (*callee == "read_integer") {
            return zplus::runtime::input::parseInteger(
                zplus::runtime::input::readRequiredLine(std::cin, "read_integer"));
        }
        return zplus::runtime::input::parseBoolean(
            zplus::runtime::input::readRequiredLine(std::cin, "read_boolean"));
    }


    if (!function && *callee == "time") {
        return builtinTime();
    }

    if (!function && *callee == "to_string") {
        if (instruction.operands.size() != 2) {
            throw std::runtime_error("to_string expects exactly one argument");
        }
        const RuntimeValue value = resolveValue(instruction.operands[1], environment);
        if (!isNumber(value)) {
            throw std::invalid_argument("to_string expects a number");
        }
        return managedHeap().makeString(
            zplus::runtime::formatNumber(std::get<double>(value)));
    }

    if (!function && *callee == "length") {
        if (instruction.operands.size() != 2) {
            throw std::runtime_error("length expects exactly one argument");
        }
        const RuntimeValue value = resolveValue(instruction.operands[1], environment);
        if (!isArray(value)) {
            throw std::runtime_error("length expects an array");
        }
        return static_cast<double>(
            std::get<RuntimeArrayPtr>(value)->elements.size()
        );
    }

    if (!function && (
        *callee == "push" || *callee == "pop" || *callee == "clear" ||
        *callee == "insert" || *callee == "remove" || *callee == "contains"
    )) {
        const std::size_t expected =
            *callee == "push" || *callee == "contains" ? 2 :
            *callee == "insert" ? 3 :
            *callee == "remove" ? 2 : 1;
        if (instruction.operands.size() != expected + 1) {
            throw std::runtime_error(
                *callee + " expects " + std::to_string(expected) +
                (expected == 1 ? " argument" : " arguments"));
        }

        const RuntimeValue arrayValue =
            resolveValue(instruction.operands[1], environment);
        if (!isArray(arrayValue)) {
            throw std::runtime_error(*callee + " expects an array as its first argument");
        }
        RuntimeArray& array = *std::get<RuntimeArrayPtr>(arrayValue);
        ManagedHeap& heap = managedHeap();

        if (*callee == "push") {
            RuntimeValue value = resolveValue(instruction.operands[2], environment);
            heap.push(array, std::move(value));
            return 0.0;
        }
        if (*callee == "pop") {
            return heap.pop(array);
        }
        if (*callee == "clear") {
            heap.clear(array);
            return 0.0;
        }

        const RuntimeValue indexValue =
            *callee == "insert" || *callee == "remove"
                ? resolveValue(instruction.operands[2], environment)
                : RuntimeValue{0.0};
        const RuntimeValue value =
            *callee == "insert"
                ? resolveValue(instruction.operands[3], environment)
                : *callee == "remove"
                    ? RuntimeValue{0.0}
                    : resolveValue(instruction.operands[2], environment);

        if (*callee == "contains") {
            const auto matches = [&value](const RuntimeValue& element) {
                if (isString(element) || isString(value)) {
                    return isString(element) && isString(value) &&
                        stringValue(element) == stringValue(value);
                }
                if (element.index() != value.index()) return false;
                if (const auto* number = std::get_if<double>(&element)) {
                    return *number == std::get<double>(value);
                }
                if (const auto* boolean = std::get_if<bool>(&element)) {
                    return *boolean == std::get<bool>(value);
                }
                if (const auto* nested = std::get_if<RuntimeArrayPtr>(&element)) {
                    return *nested == std::get<RuntimeArrayPtr>(value);
                }
                if (const auto* structure =
                        std::get_if<RuntimeStructPtr>(&element)) {
                    return *structure == std::get<RuntimeStructPtr>(value);
                }
                return false;
            };
            return std::any_of(
                array.elements.begin(), array.elements.end(), matches);
        }

        if (!isNumber(indexValue)) {
            throw std::runtime_error(*callee + " index must be a number");
        }
        const double rawIndex = std::get<double>(indexValue);
        if (!std::isfinite(rawIndex) || std::floor(rawIndex) != rawIndex ||
            rawIndex < 0.0 ||
            rawIndex >= static_cast<double>(std::numeric_limits<std::size_t>::max())) {
            throw std::out_of_range(*callee + " index must be a non-negative integer");
        }
        const std::size_t index = static_cast<std::size_t>(rawIndex);
        if (*callee == "insert") {
            heap.insert(array, index, value);
            return 0.0;
        }
        return heap.remove(array, index);
    }


    if (!function) {
        function = module.findFunction(*callee);
    }

    if (!function) {

        throw std::runtime_error(
            "unknown function '" +
            *callee +
            "'"
        );
    }

    const std::size_t sourceArgumentCount = instruction.operands.size() - 1;
    const std::size_t argumentCount =
        closureCaptures.size() + sourceArgumentCount;
    const auto invoke = [&](std::span<RuntimeValue> arguments) -> RuntimeValue {
        ExecutionResult result = executeFunction(
            module,
            *function,
            arguments,
            environment.parent
        );
        if (result.status != 0) {
            throw std::runtime_error(
                "function '" + *callee + "' failed"
            );
        }
        return std::move(result.value);
    };

    if (argumentCount == 0) {
        return invoke({});
    }

    const auto invokeInline = [&]<std::size_t Count>() -> RuntimeValue {
        std::array<RuntimeValue, Count> arguments{};
        for (std::size_t i = 0; i < closureCaptures.size(); ++i) {
            arguments[i] = closureCaptures[i];
        }
        for (std::size_t i = 0; i < sourceArgumentCount; ++i) {
            arguments[closureCaptures.size() + i] =
                resolveValue(instruction.operands[i + 1], environment);
        }
        return invoke(std::span<RuntimeValue>(arguments));
    };

    switch (argumentCount) {
        case 1: return invokeInline.template operator()<1>();
        case 2: return invokeInline.template operator()<2>();
        case 3: return invokeInline.template operator()<3>();
        case 4: return invokeInline.template operator()<4>();
        case 5: return invokeInline.template operator()<5>();
        case 6: return invokeInline.template operator()<6>();
        case 7: return invokeInline.template operator()<7>();
        case 8: return invokeInline.template operator()<8>();
        default: {
            std::vector<RuntimeValue> arguments;
            arguments.reserve(argumentCount);
            arguments.insert(arguments.end(),
                             closureCaptures.begin(), closureCaptures.end());
            for (std::size_t i = 0; i < sourceArgumentCount; ++i) {
                arguments.push_back(resolveValue(
                    instruction.operands[i + 1],
                    environment
                ));
            }
            return invoke(std::span<RuntimeValue>(arguments));
        }
    }
}


static std::int64_t integerBinary(
    zplus::ir::Opcode opcode,
    std::int64_t left,
    std::int64_t right
) {
    const std::uint64_t unsignedLeft = std::bit_cast<std::uint64_t>(left);
    const std::uint64_t unsignedRight = std::bit_cast<std::uint64_t>(right);
    switch (opcode) {
        case zplus::ir::Opcode::Add:
            return std::bit_cast<std::int64_t>(unsignedLeft + unsignedRight);
        case zplus::ir::Opcode::Sub:
            return std::bit_cast<std::int64_t>(unsignedLeft - unsignedRight);
        case zplus::ir::Opcode::Mul:
            return std::bit_cast<std::int64_t>(unsignedLeft * unsignedRight);
        case zplus::ir::Opcode::Div:
            if (right == 0) throw std::runtime_error("integer division by zero");
            if (left == std::numeric_limits<std::int64_t>::min() && right == -1) {
                throw std::runtime_error("integer division overflow");
            }
            return left / right;
        case zplus::ir::Opcode::Mod:
            if (right == 0) throw std::runtime_error("integer remainder by zero");
            if (left == std::numeric_limits<std::int64_t>::min() && right == -1) {
                throw std::runtime_error("integer remainder overflow");
            }
            return left % right;
        default:
            throw std::runtime_error("unsupported integer arithmetic operation");
    }
}

static std::uint64_t promoteIntegerBits(
    const RuntimeValue& value,
    zplus::semantic::TypeKind target
) {
    std::uint64_t bits = integerBits(value);
    zplus::semantic::TypeKind source = zplus::semantic::TypeKind::Int;
    if (const auto* fixed = std::get_if<FixedInteger>(&value)) {
        source = fixed->type;
    }
    if (zplus::semantic::isSignedIntegerType(source)) {
        const unsigned sourceWidth =
            zplus::semantic::integerWidthBits(source);
        if (sourceWidth < 64 &&
            (bits & (std::uint64_t{1} << (sourceWidth - 1)))) {
            bits |= ~integerMask(source);
        }
    }
    return bits & integerMask(target);
}

static RuntimeValue fixedIntegerBinary(
    zplus::ir::Opcode opcode,
    const RuntimeValue& left,
    const RuntimeValue& right,
    zplus::semantic::TypeKind resultType
) {
    const unsigned width = zplus::semantic::integerWidthBits(resultType);
    const std::uint64_t mask = integerMask(resultType);
    const std::uint64_t l = promoteIntegerBits(left, resultType);
    const std::uint64_t r = promoteIntegerBits(right, resultType);
    std::uint64_t result = 0;
    switch (opcode) {
        case zplus::ir::Opcode::Add: result = l + r; break;
        case zplus::ir::Opcode::Sub: result = l - r; break;
        case zplus::ir::Opcode::Mul: result = l * r; break;
        case zplus::ir::Opcode::BitAnd: result = l & r; break;
        case zplus::ir::Opcode::BitOr: result = l | r; break;
        case zplus::ir::Opcode::BitXor: result = l ^ r; break;
        case zplus::ir::Opcode::ShiftLeft:
        case zplus::ir::Opcode::ShiftRight:
        case zplus::ir::Opcode::ShiftLeftAssign:
        case zplus::ir::Opcode::ShiftRightAssign: {
            if (zplus::semantic::isSignedIntegerType(
                    std::get_if<FixedInteger>(&right)
                        ? std::get<FixedInteger>(right).type
                        : zplus::semantic::TypeKind::Int) &&
                signedInteger(right) < 0) {
                throw std::out_of_range("integer shift count cannot be negative");
            }
            const std::uint64_t shift = integerBits(right);
            if (shift >= width) {
                throw std::out_of_range("integer shift count is out of range");
            }
            if (opcode == zplus::ir::Opcode::ShiftLeft ||
                opcode == zplus::ir::Opcode::ShiftLeftAssign) {
                result = l << shift;
            } else if (zplus::semantic::isSignedIntegerType(resultType)) {
                result = static_cast<std::uint64_t>(
                    signedInteger(makeFixedInteger(l, resultType)) >> shift);
            } else {
                result = l >> shift;
            }
            break;
        }
        case zplus::ir::Opcode::Div:
        case zplus::ir::Opcode::Mod: {
            if (r == 0) {
                throw std::runtime_error(
                    opcode == zplus::ir::Opcode::Div
                        ? "integer division by zero"
                        : "integer remainder by zero");
            }
            if (zplus::semantic::isSignedIntegerType(resultType)) {
                const std::int64_t signedLeft =
                    signedInteger(makeFixedInteger(l, resultType));
                const std::int64_t signedRight =
                    signedInteger(makeFixedInteger(r, resultType));
                const std::int64_t minimum =
                    width == 64
                        ? std::numeric_limits<std::int64_t>::min()
                        : -(std::int64_t{1} << (width - 1));
                if (signedLeft == minimum && signedRight == -1) {
                    throw std::runtime_error("integer division overflow");
                }
                result = static_cast<std::uint64_t>(
                    opcode == zplus::ir::Opcode::Div
                        ? signedLeft / signedRight
                        : signedLeft % signedRight);
            } else {
                result = opcode == zplus::ir::Opcode::Div ? l / r : l % r;
            }
            break;
        }
        default:
            throw std::runtime_error("unsupported fixed-width integer operation");
    }
    return makeFixedInteger(result & mask, resultType);
}

static RuntimeValue typedIntegerBinary(
    zplus::ir::Opcode opcode,
    const RuntimeValue& left,
    const RuntimeValue& right,
    zplus::semantic::TypeKind resultType
) {
    if (resultType == zplus::semantic::TypeKind::Int) {
        if (opcode == zplus::ir::Opcode::BitAnd ||
            opcode == zplus::ir::Opcode::BitOr ||
            opcode == zplus::ir::Opcode::BitXor ||
            opcode == zplus::ir::Opcode::ShiftLeft ||
            opcode == zplus::ir::Opcode::ShiftRight ||
            opcode == zplus::ir::Opcode::AndAssign ||
            opcode == zplus::ir::Opcode::OrAssign ||
            opcode == zplus::ir::Opcode::XorAssign ||
            opcode == zplus::ir::Opcode::ShiftLeftAssign ||
            opcode == zplus::ir::Opcode::ShiftRightAssign) {
            return applyBitwise(
                opcode, signedInteger(left), signedInteger(right));
        }
        return integerBinary(opcode, signedInteger(left), signedInteger(right));
    }
    return fixedIntegerBinary(opcode, left, right, resultType);
}

static RuntimeValue convertNumericValue(
    const RuntimeValue& source,
    zplus::semantic::TypeKind target
) {
    using zplus::semantic::TypeKind;
    if (target == TypeKind::Number) return toNumber(source);
    if (!zplus::semantic::isIntegerType(target)) {
        throw std::runtime_error("invalid numeric conversion target");
    }

    const unsigned width = zplus::semantic::integerWidthBits(target);
    const bool targetSigned = zplus::semantic::isSignedIntegerType(target);
    std::uint64_t bits = 0;
    if (isInteger(source)) {
        const auto sourceType = runtimeIntegerType(source);
        const bool sourceSigned =
            zplus::semantic::isSignedIntegerType(sourceType.kind);
        const std::uint64_t sourceBits = integerBits(source);
        if (targetSigned) {
            const std::int64_t minimum =
                width == 64 ? std::numeric_limits<std::int64_t>::min()
                            : -(std::int64_t{1} << (width - 1));
            const std::int64_t maximum =
                width == 64 ? std::numeric_limits<std::int64_t>::max()
                            : (std::int64_t{1} << (width - 1)) - 1;
            if (!sourceSigned) {
                if (sourceBits > static_cast<std::uint64_t>(maximum)) {
                    throw std::out_of_range(
                        "integer conversion is outside the destination range");
                }
                bits = sourceBits;
            } else {
                const std::int64_t value = signedInteger(source);
                if (value < minimum || value > maximum) {
                    throw std::out_of_range(
                        "integer conversion is outside the destination range");
                }
                bits = std::bit_cast<std::uint64_t>(value);
            }
        } else {
            if (sourceSigned) {
                const std::int64_t value = signedInteger(source);
                if (value < 0) {
                    throw std::out_of_range(
                        "negative integer cannot be converted to an unsigned type");
                }
                bits = static_cast<std::uint64_t>(value);
            } else {
                bits = sourceBits;
            }
            if (width < 64 && bits > integerMask(target)) {
                throw std::out_of_range(
                    "integer conversion is outside the destination range");
            }
        }
    } else if (isNumber(source)) {
        const double original = std::get<double>(source);
        const double value = std::trunc(original);
        if (!std::isfinite(value)) {
            throw std::out_of_range(
                "non-finite number cannot be converted to an integer");
        }
        if (!targetSigned && original < 0.0) {
            throw std::out_of_range(
                "negative number cannot be converted to an unsigned integer");
        }
        const double upper = std::ldexp(1.0, targetSigned ? width - 1 : width);
        const double lower = targetSigned ? -upper : 0.0;
        if (value < lower || value >= upper) {
            throw std::out_of_range(
                "number conversion is outside the destination range");
        }
        if (targetSigned) {
            bits = std::bit_cast<std::uint64_t>(
                static_cast<std::int64_t>(value));
        } else {
            bits = static_cast<std::uint64_t>(value);
        }
    } else {
        throw std::runtime_error("numeric conversion requires a number");
    }

    if (target == TypeKind::Int) {
        return std::bit_cast<std::int64_t>(bits);
    }
    return makeFixedInteger(bits, target);
}

template <typename Operation>
static RuntimeValue numericBinary(
    const zplus::ir::Instruction& instruction,
    const Environment& environment,
    Operation operation
) {
    if (instruction.operands.size() < 2) {
        throw std::runtime_error(
            std::string(zplus::ir::opcodeToString(instruction.opcode())) +
            " requires two operands"
        );
    }


    const double left =
        toNumber(
            resolveValue(
                instruction.operands[0],
                environment
            )
        );

    const double right =
        toNumber(
            resolveValue(
                instruction.operands[1],
                environment
            )
        );


    return operation(
        left,
        right
    );
}


static ExecutionResult executeFunction(
    const zplus::ir::Module& module,
    const zplus::ir::Function& function,
    std::span<RuntimeValue> arguments,
    Environment* parentEnvironment
) {

    if (function.isInterrupt) {
        throw std::runtime_error(
            "interpreter cannot execute an interrupt handler; use the "
            "x86_64-freestanding native backend");
    }

    RuntimeFrameScope frame(function);
    ExecutionResult result;

    Environment environment;
    environment.parent = parentEnvironment;
    environment.globals = parentEnvironment
        ? (parentEnvironment->globals
               ? parentEnvironment->globals
               : parentEnvironment)
        : nullptr;
    environment.prepareSlots(function.runtimeSlotCount);
    RuntimePointerLifetimeScope pointerLifetime(environment);
    EnvironmentRootScope environmentRoot(environment);


    for (
        std::size_t i = 0;
        i < function.parameters.size();
        ++i
    ) {

        const auto& parameter =
            function.parameters[i];

        if (!parameter.valid()) {
            continue;
        }

        if (i < arguments.size()) {
            if (isNativeAggregateType(module, parameter.type)) {
                const std::size_t size =
                    nativeAggregateSize(module, parameter.type);
                const RuntimeValue& source = arguments[i];
                std::vector<std::uint8_t> bytes;
                if (const auto* aggregate =
                        std::get_if<RuntimeNativeAggregateStorage>(&source)) {
                    bytes = aggregate->bytes;
                } else {
                    bytes = readRuntimeBytes(rawPointerAddress(source), size);
                }
                RuntimeNativeAggregateStorage storage;
                storage.bytes = bytes;
                if (parameter.runtimeSlot !=
                    zplus::ir::kInvalidRuntimeSlot) {
                    environment.slot(parameter.runtimeSlot) =
                        std::move(storage);
                } else {
                    environment[parameter.name] = std::move(storage);
                }
                zplus::ir::Value target{
                    parameter.name, zplus::ir::Value::Kind::Identifier};
                target.runtimeSlot = parameter.runtimeSlot;
                const ResolvedRuntimeStorage destination =
                    resolveStorage(target, environment);
                const std::uintptr_t destinationAddress =
                    runtimePointerTable.addressOf(
                        *destination.owner, *destination.value);
                writeRuntimeBytes(destinationAddress, bytes);
            } else {
                if (parameter.runtimeSlot !=
                    zplus::ir::kInvalidRuntimeSlot) {
                    environment.slot(parameter.runtimeSlot) =
                        std::move(arguments[i]);
                } else {
                    environment[parameter.name] = std::move(arguments[i]);
                }
            }

        } else {

            if (parameter.runtimeSlot != zplus::ir::kInvalidRuntimeSlot) {
                environment.slot(parameter.runtimeSlot) = 0.0;
            } else {
                environment[parameter.name] = 0.0;
            }
        }
    }


    const zplus::ir::BasicBlock* block =
        function.entryBlock();

    if (!block) {
        return result;
    }


    std::size_t ip = 0;
    struct ExceptionHandler {
        std::string blockLabel;
        zplus::ir::Value errorBinding;
        std::size_t deferScopeDepth = 0;
        std::size_t deferredCallDepth = 0;
    };
    std::vector<ExceptionHandler> exceptionHandlers;
    struct DeferredCall {
        std::string callee;
        std::vector<RuntimeValue> arguments;
        std::size_t rootStart = 0;
    };
    std::vector<DeferredCall> deferredCalls;
    std::vector<std::size_t> deferScopeMarks;

    const auto runDeferredTo = [&](std::size_t targetDepth) {
        std::exception_ptr firstError;
        while (deferredCalls.size() > targetDepth) {
            DeferredCall deferred = std::move(deferredCalls.back());
            deferredCalls.pop_back();
            try {
                Environment deferredEnvironment;
                deferredEnvironment.parent = &environment;
                deferredEnvironment.globals = environment.globals;
                EnvironmentRootScope deferredRoot(deferredEnvironment);
                zplus::ir::Instruction deferredInstruction{Opcode::Call};
                deferredInstruction.operands.emplace_back(
                    deferred.callee, zplus::ir::Value::Kind::Identifier);
                for (std::size_t i = 0; i < deferred.arguments.size(); ++i) {
                    const std::string captureName =
                        "__zplus_defer_arg_" + std::to_string(i);
                    deferredEnvironment[captureName] =
                        deferred.arguments[i];
                    deferredInstruction.operands.emplace_back(
                        captureName, zplus::ir::Value::Kind::Identifier);
                }
                static_cast<void>(executeCall(
                    module, deferredInstruction, deferredEnvironment));
            } catch (...) {
                if (!firstError) firstError = std::current_exception();
            }
            environment.deferredRoots.resize(deferred.rootStart);
        }
        if (firstError) std::rethrow_exception(firstError);
    };


    while (block) {

        if (
            ip >=
            block->instructions.size()
        ) {

            // Well-formed IR blocks end in a terminator.
            return result;
        }


        const zplus::ir::Instruction&
            instruction =
                block->instructions[ip];
        activeRuntimeLocation = instruction.location;


        const Opcode op = instruction.opcode();

        try {


        if (instruction.isEmpty()) {

            ++ip;
            continue;
        }

        if (!zplus::ir::isValidOpcode(op)) {
            throw std::runtime_error("invalid IR opcode '<invalid>'");
        }

        if (op == Opcode::TryPush) {
            if (instruction.operands.size() != 2) {
                throw std::runtime_error(
                    "try_push requires a handler label and error binding");
            }
            exceptionHandlers.push_back({
                instruction.operands[0].name,
                instruction.operands[1],
                deferScopeMarks.size(),
                deferredCalls.size()
            });
            ++ip;
            continue;
        }

        if (op == Opcode::TryPop) {
            if (exceptionHandlers.empty()) {
                throw std::runtime_error("try_pop has no active handler");
            }
            exceptionHandlers.pop_back();
            ++ip;
            continue;
        }

        if (op == Opcode::Throw) {
            if (instruction.operands.size() != 1) {
                throw std::runtime_error("throw requires one error value");
            }
            const RuntimeValue value =
                resolveValue(instruction.operands[0], environment);
            std::string message = valueToString(value);
            if (isStruct(value)) {
                const RuntimeStructPtr structure = std::get<RuntimeStructPtr>(value);
                if (structure->typeName == "Error") {
                    const auto field = structure->fields.find("message");
                    if (field != structure->fields.end() && isString(field->second)) {
                        message = stringValue(field->second);
                    }
                }
            }
            throw std::runtime_error(std::move(message));
        }

        if (op == Opcode::ScopePush) {
            deferScopeMarks.push_back(deferredCalls.size());
            ++ip;
            continue;
        }

        if (op == Opcode::ScopePop) {
            if (deferScopeMarks.empty()) {
                throw std::runtime_error("scope_pop has no active scope");
            }
            const std::size_t targetDepth = deferScopeMarks.back();
            deferScopeMarks.pop_back();
            runDeferredTo(targetDepth);
            ++ip;
            continue;
        }

        if (op == Opcode::DeferPush) {
            if (instruction.operands.empty() ||
                instruction.operands.front().kind !=
                    zplus::ir::Value::Kind::Identifier) {
                throw std::runtime_error(
                    "defer requires a named function call");
            }
            DeferredCall deferred;
            deferred.callee = instruction.operands.front().name;
            deferred.rootStart = environment.deferredRoots.size();
            deferred.arguments.reserve(instruction.operands.size() - 1);
            for (std::size_t i = 1; i < instruction.operands.size(); ++i) {
                deferred.arguments.push_back(
                    resolveValue(instruction.operands[i], environment));
                environment.deferredRoots.push_back(deferred.arguments.back());
            }
            deferredCalls.push_back(std::move(deferred));
            ++ip;
            continue;
        }


        if (op == Opcode::Alloc) {

            if (instruction.operands.empty()) {

                throw std::runtime_error(
                    "alloc requires a variable name"
                );
            }

            const std::string& name = instruction.operands[0].name;
            const auto& binding = instruction.operands[0];
            if (binding.runtimeSlot != zplus::ir::kInvalidRuntimeSlot) {
                Environment* storage = binding.globalSlot
                    ? environment.globals
                    : &environment;
                if (!storage) {
                    throw std::runtime_error("module global storage is unavailable");
                }
                storage->slot(binding.runtimeSlot) =
                    isNativeAggregateType(module, binding.type)
                        ? RuntimeValue(RuntimeNativeAggregateStorage{
                            std::vector<std::uint8_t>(
                                nativeAggregateSize(module, binding.type))})
                        : RuntimeValue(0.0);
                ++ip;
                continue;
            }
            const bool isModuleGlobal =
                environment.parent &&
                std::find(
                    module.globalVariables.begin(),
                    module.globalVariables.end(),
                    name
                ) != module.globalVariables.end();
            const RuntimeValue initial =
                isNativeAggregateType(module, binding.type)
                    ? RuntimeValue(RuntimeNativeAggregateStorage{
                        std::vector<std::uint8_t>(
                            nativeAggregateSize(module, binding.type))})
                    : RuntimeValue(0.0);
            if (isModuleGlobal) {
                (*environment.parent)[name] = initial;
            } else {
                environment[name] = initial;
            }

            ++ip;
            continue;
        }


        if (op == Opcode::Freeze) {

            // Semantic analysis enforces immutability.
            ++ip;
            continue;
        }


        if (op == Opcode::Param) {

            ++ip;
            continue;
        }


        if (op == Opcode::Move || op == Opcode::PointerCast) {

            if (instruction.operands.empty()) {

                throw std::runtime_error(
                    "mov requires a source operand"
                );
            }

            RuntimeValue source = resolveValue(
                instruction.operands[0], environment);
            if (op == Opcode::PointerCast) {
                const bool resultIsPointer =
                    instruction.resultType.kind ==
                    zplus::semantic::TypeKind::Pointer;
                if (resultIsPointer) {
                    if (const auto* pointer =
                            std::get_if<RuntimePointer>(&source)) {
                        const auto& sourceType =
                            instruction.operands[0].type;
                        const bool samePointeeType =
                            sourceType.kind ==
                                zplus::semantic::TypeKind::Pointer &&
                            sourceType.elementType &&
                            instruction.resultType.elementType &&
                            zplus::semantic::typesEqual(
                                *sourceType.elementType,
                                *instruction.resultType.elementType);
                        source = RuntimePointer{
                            pointer->address,
                            pointer->aggregateBase != 0
                                ? pointer->slotAddress
                                : (samePointeeType ? pointer->slotAddress : 0),
                            pointer->aggregateBase,
                            pointer->aggregateSize};
                    } else {
                        source = RuntimePointer{rawPointerAddress(source), 0};
                    }
                } else if (zplus::semantic::isIntegerType(
                               instruction.resultType.kind)) {
                    source = makeFixedInteger(
                        rawPointerAddress(source),
                        instruction.resultType.kind);
                }
            }
            storeResult(instruction, std::move(source), environment);

            ++ip;
            continue;
        }


        if (op == Opcode::Store) {

            if (instruction.operands.size() < 2) {

                throw std::runtime_error(
                    "store requires a target and value"
                );
            }

            const RuntimeValue value =
                resolveValue(instruction.operands[1], environment);
            if (isNativeAggregateType(module, instruction.operands[0].type)) {
                if (!std::holds_alternative<RuntimePointer>(value)) {
                    if (const auto* aggregate =
                            std::get_if<RuntimeNativeAggregateStorage>(&value)) {
                        const ResolvedRuntimeStorage target =
                            resolveStorage(instruction.operands[0], environment);
                        const std::uintptr_t targetAddress =
                            runtimePointerTable.addressOf(
                                *target.owner, *target.value);
                        writeRuntimeBytes(targetAddress, aggregate->bytes);
                    } else {
                        throw std::runtime_error(
                            "native aggregate local store requires pointer-backed "
                            "or aggregate storage source");
                    }
                } else {
                    const ResolvedRuntimeStorage target =
                        resolveStorage(instruction.operands[0], environment);
                    const std::size_t size =
                        nativeAggregateSize(module, instruction.operands[0].type);
                    const auto bytes =
                        readRuntimeBytes(rawPointerAddress(value), size);
                    writeRuntimeBytes(
                        runtimePointerTable.addressOf(
                            *target.owner, *target.value),
                        bytes);
                }
            } else {
                storeVariable(environment, instruction.operands[0], value);
            }

            ++ip;
            continue;
        }

        if (op == Opcode::Array) {
            std::vector<RuntimeValue> elements;
            elements.reserve(instruction.operands.size());
            for (const auto& operand : instruction.operands) {
                elements.push_back(resolveValue(operand, environment));
            }
            storeResult(
                instruction,
                managedHeap().makeArray(std::move(elements)),
                environment
            );
            ++ip;
            continue;
        }

        if (op == Opcode::StructNew) {
            if (instruction.operands.empty()) {
                throw std::runtime_error("struct_new requires a type name");
            }
            const auto* structureType =
                module.findStructType(instruction.operands[0].name);
            if (!structureType) {
                throw std::runtime_error(
                    "unknown struct type '" + instruction.operands[0].name + "'");
            }
            const std::size_t argumentCount = instruction.operands.size() - 1;
            if (argumentCount > structureType->fields.size()) {
                throw std::runtime_error(
                    "too many constructor arguments for '" + structureType->name + "'");
            }

            std::unordered_map<std::string, RuntimeValue> fields;
            std::vector<RuntimeValue> roots;
            roots.reserve(structureType->fields.size());
            for (std::size_t i = 0; i < structureType->fields.size(); ++i) {
                const auto& field = structureType->fields[i];
                RuntimeValue value;
                if (i < argumentCount) {
                    value = resolveValue(instruction.operands[i + 1], environment);
                } else if (field.hasDefault) {
                    value = resolveValue(field.defaultValue, environment);
                } else {
                    throw std::runtime_error(
                        "missing required constructor argument '" + field.name +
                        "' for '" + structureType->name + "'");
                }
                roots.push_back(value);
                fields.emplace(field.name, std::move(value));
            }
            storeResult(
                instruction,
                managedHeap().makeStruct(structureType->name, std::move(fields), roots),
                environment
            );
            ++ip;
            continue;
        }

        if (op == Opcode::Index) {
            if (instruction.operands.size() != 2) {
                throw std::runtime_error("index requires an array and an index");
            }
            const RuntimeValue object = resolveValue(instruction.operands[0], environment);
            if (!isArray(object)) {
                throw std::runtime_error("index operation requires an array value");
            }
            const auto& array = *std::get<RuntimeArrayPtr>(object);
            const std::size_t index = checkedArrayIndex(
                resolveValue(instruction.operands[1], environment),
                array
            );
            storeResult(instruction, array.elements[index], environment);
            ++ip;
            continue;
        }

        if (op == Opcode::IndexStore) {
            if (instruction.operands.size() != 3) {
                throw std::runtime_error(
                    "index_store requires an array, an index, and a value"
                );
            }
            const RuntimeValue object = resolveValue(instruction.operands[0], environment);
            if (!isArray(object)) {
                throw std::runtime_error("indexed assignment requires an array value");
            }
            const auto array = std::get<RuntimeArrayPtr>(object);
            const std::size_t index = checkedArrayIndex(
                resolveValue(instruction.operands[1], environment),
                *array
            );
            array->elements[index] = resolveValue(instruction.operands[2], environment);
            ++ip;
            continue;
        }

        if (op == Opcode::Member) {
            if (instruction.operands.size() != 2) {
                throw std::runtime_error("member requires an object and member name");
            }
            const RuntimeValue object =
                resolveValue(instruction.operands[0], environment);
            if (!isStruct(object)) {
                if (isString(object)) {
                    const std::string qualifiedName =
                        stringValue(object) + "." + instruction.operands[1].name;
                    const std::string variableName =
                        module.resolveVariable(qualifiedName);
                    if (variableName != qualifiedName) {
                        storeResult(
                            instruction,
                            resolveValue(
                                zplus::ir::Value{
                                    variableName,
                                    zplus::ir::Value::Kind::Identifier},
                                environment),
                            environment);
                        ++ip;
                        continue;
                    }
                }
                throw std::runtime_error("member access requires a struct value");
            }
            auto* structure = std::get<RuntimeStructPtr>(object);
            const auto field = structure->fields.find(instruction.operands[1].name);
            if (field == structure->fields.end()) {
                throw std::runtime_error(
                    "struct '" + structure->typeName + "' has no field '" +
                    instruction.operands[1].name + "'");
            }
            storeResult(instruction, field->second, environment);
            ++ip;
            continue;
        }

        if (op == Opcode::MemberStore) {
            if (instruction.operands.size() != 3) {
                throw std::runtime_error(
                    "member_store requires an object, member name, and value");
            }
            const RuntimeValue object =
                resolveValue(instruction.operands[0], environment);
            if (!isStruct(object)) {
                if (isString(object)) {
                    const std::string qualifiedName =
                        stringValue(object) + "." + instruction.operands[1].name;
                    const std::string variableName =
                        module.resolveVariable(qualifiedName);
                    if (variableName != qualifiedName) {
                        storeVariable(
                            environment,
                            zplus::ir::Value{
                                variableName,
                                zplus::ir::Value::Kind::Identifier},
                            resolveValue(instruction.operands[2], environment));
                        ++ip;
                        continue;
                    }
                }
                throw std::runtime_error(
                    "member assignment requires a struct value");
            }
            auto* structure = std::get<RuntimeStructPtr>(object);
            const auto field = structure->fields.find(instruction.operands[1].name);
            if (field == structure->fields.end()) {
                throw std::runtime_error(
                    "struct '" + structure->typeName + "' has no field '" +
                    instruction.operands[1].name + "'");
            }
            field->second = resolveValue(instruction.operands[2], environment);
            ++ip;
            continue;
        }


        if (op == Opcode::AddressOf) {
            if (instruction.operands.size() != 1) {
                throw std::runtime_error("address_of requires one operand");
            }
            const ResolvedRuntimeStorage storage =
                resolveStorage(instruction.operands[0], environment);
            const std::uintptr_t address =
                runtimePointerTable.addressOf(*storage.owner, *storage.value);
            RuntimePointer pointer{address, address};
            const zplus::semantic::Type* aggregateType = nullptr;
            if (instruction.resultType.kind ==
                    zplus::semantic::TypeKind::Pointer &&
                instruction.resultType.elementType) {
                aggregateType = instruction.resultType.elementType.get();
            } else if (instruction.operands[0].type.kind ==
                           zplus::semantic::TypeKind::Custom) {
                aggregateType = &instruction.operands[0].type;
            }
            if (aggregateType &&
                isNativeAggregateType(module, *aggregateType)) {
                pointer.aggregateBase = address;
                pointer.aggregateSize =
                    nativeAggregateSize(module, *aggregateType);
            }
            storeResult(instruction, pointer, environment);
            ++ip;
            continue;
        }

        if (op == Opcode::StoreIndirect) {
            if (instruction.operands.size() != 2) {
                throw std::runtime_error(
                    "store_indirect requires a pointer and a value");
            }
            const RuntimeValue pointer =
                resolveValue(instruction.operands[0], environment);
            if (!instruction.operands[0].type.elementType) {
                throw std::runtime_error("indirect store requires a typed pointer");
            }
            storePointerValue(
                pointer, *instruction.operands[0].type.elementType,
                resolveValue(instruction.operands[1], environment));
            ++ip;
            continue;
        }

        if (op == Opcode::Load) {

            if (instruction.operands.empty()) {

                throw std::runtime_error(
                    "load requires an operand"
                );
            }

            const auto& operand = instruction.operands[0];
            if (operand.type.kind == zplus::semantic::TypeKind::Pointer &&
                operand.type.elementType) {
                storeResult(instruction,
                            loadPointerValue(resolveValue(operand, environment),
                                             *operand.type.elementType),
                            environment);
            } else {
                storeResult(
                    instruction,
                    resolveValue(operand, environment),
                    environment);
            }

            ++ip;
            continue;
        }

        if (op == Opcode::ConvertInt) {
            const RuntimeValue source =
                resolveValue(instruction.operands.at(0), environment);
            storeResult(
                instruction,
                convertNumericValue(source, instruction.resultType.kind),
                environment);
            ++ip;
            continue;
        }

        if (op == Opcode::Add) {

            if (instruction.operands.size() < 2) {

                throw std::runtime_error(
                    "add requires two operands"
                );
            }


            const RuntimeValue left =
                resolveValue(
                    instruction.operands[0],
                    environment
                );

            const RuntimeValue right =
                resolveValue(
                    instruction.operands[1],
                    environment
                );

            const bool leftPointer =
                instruction.operands[0].type.kind ==
                    zplus::semantic::TypeKind::Pointer;
            const bool rightPointer =
                instruction.operands[1].type.kind ==
                    zplus::semantic::TypeKind::Pointer;
            if (leftPointer || rightPointer) {
                if (leftPointer && rightPointer) {
                    throw std::runtime_error(
                        "cannot add two pointers");
                }
                const auto& pointerType = leftPointer
                    ? instruction.operands[0].type
                    : instruction.operands[1].type;
                const RuntimeValue& offset = leftPointer ? right : left;
                std::uint64_t offsetBits = integerBits(offset);
                if (zplus::semantic::isSignedIntegerType(
                        runtimeIntegerType(offset).kind)) {
                    offsetBits = std::bit_cast<std::uint64_t>(
                        signedInteger(offset));
                }
                const std::uint64_t scaled =
                    offsetBits * pointerElementStride(pointerType, module);
                const RuntimeValue& pointerValue =
                    leftPointer ? left : right;
                const std::uintptr_t address =
                    rawPointerAddress(pointerValue) +
                    static_cast<std::uintptr_t>(scaled);
                const auto* pointer =
                    std::get_if<RuntimePointer>(&pointerValue);
                storeResult(
                    instruction,
                    RuntimePointer{
                        address,
                        pointer ? pointer->slotAddress : 0,
                        pointer ? pointer->aggregateBase : 0,
                        pointer ? pointer->aggregateSize : 0},
                    environment);
                ++ip;
                continue;
            }

            if (
                isString(left) ||
                isString(right)
            ) {

                storeResult(
                    instruction,
                    managedHeap().makeString(
                        valueToString(left) + valueToString(right)
                    ),
                    environment
                );

            } else {
                if (zplus::semantic::isIntegerType(
                        instruction.resultType.kind)) {
                    if (!isInteger(left) || !isInteger(right)) {
                        throw std::runtime_error(
                            "integer addition received a non-integer value");
                    }
                    RuntimeValue integerResult = typedIntegerBinary(
                        op, left, right, instruction.resultType.kind);
                    storeResult(instruction, std::move(integerResult), environment);
                } else {
                    storeResult(instruction, toNumber(left) + toNumber(right),
                                environment);
                }
            }

            ++ip;
            continue;
        }


        if (op == Opcode::Sub) {
            const bool leftPointer =
                instruction.operands.size() >= 2 &&
                instruction.operands[0].type.kind ==
                    zplus::semantic::TypeKind::Pointer;
            const bool rightPointer =
                instruction.operands.size() >= 2 &&
                instruction.operands[1].type.kind ==
                    zplus::semantic::TypeKind::Pointer;
            if (leftPointer && rightPointer) {
                const auto stride =
                    pointerElementStride(instruction.operands[0].type, module);
                const std::uint64_t differenceBits =
                    static_cast<std::uint64_t>(rawPointerAddress(
                        resolveValue(instruction.operands[0], environment))) -
                    static_cast<std::uint64_t>(rawPointerAddress(
                        resolveValue(instruction.operands[1], environment)));
                const std::int64_t difference =
                    std::bit_cast<std::int64_t>(differenceBits);
                storeResult(
                    instruction,
                    makeFixedInteger(
                        std::bit_cast<std::uint64_t>(
                            difference / static_cast<std::int64_t>(stride)),
                        instruction.resultType.kind),
                    environment);
                ++ip;
                continue;
            }
            if (leftPointer) {
                const std::uint64_t offsetBits = integerBits(
                    resolveValue(instruction.operands[1], environment));
                const std::uint64_t scaled =
                    offsetBits * pointerElementStride(
                        instruction.operands[0].type, module);
                const RuntimeValue pointerValue =
                    resolveValue(instruction.operands[0], environment);
                const std::uintptr_t address =
                    rawPointerAddress(pointerValue) -
                    static_cast<std::uintptr_t>(scaled);
                const auto* pointer =
                    std::get_if<RuntimePointer>(&pointerValue);
                storeResult(
                    instruction,
                    RuntimePointer{
                        address,
                        pointer ? pointer->slotAddress : 0,
                        pointer ? pointer->aggregateBase : 0,
                        pointer ? pointer->aggregateSize : 0},
                    environment);
                ++ip;
                continue;
            }

            if (zplus::semantic::isIntegerType(
                    instruction.resultType.kind)) {
                const auto left = resolveValue(instruction.operands.at(0), environment);
                const auto right = resolveValue(instruction.operands.at(1), environment);
                if (!isInteger(left) || !isInteger(right)) {
                    throw std::runtime_error(
                        "integer subtraction received a non-integer value");
                }
                RuntimeValue integerResult = typedIntegerBinary(
                    op, left, right, instruction.resultType.kind);
                storeResult(instruction, std::move(integerResult), environment);
            } else {
                storeResult(instruction, numericBinary(instruction, environment,
                    [](double left, double right) { return left - right; }),
                    environment);
            }

            ++ip;
            continue;
        }


        if (op == Opcode::Mul) {

            if (zplus::semantic::isIntegerType(
                    instruction.resultType.kind)) {
                const auto left = resolveValue(instruction.operands.at(0), environment);
                const auto right = resolveValue(instruction.operands.at(1), environment);
                if (!isInteger(left) || !isInteger(right)) {
                    throw std::runtime_error(
                        "integer multiplication received a non-integer value");
                }
                storeResult(instruction,
                    typedIntegerBinary(
                        op, left, right, instruction.resultType.kind),
                    environment);
            } else {
                storeResult(instruction, numericBinary(instruction, environment,
                    [](double left, double right) { return left * right; }),
                    environment);
            }

            ++ip;
            continue;
        }


        if (op == Opcode::Div) {

            if (zplus::semantic::isIntegerType(
                    instruction.resultType.kind)) {
                const auto left = resolveValue(instruction.operands.at(0), environment);
                const auto right = resolveValue(instruction.operands.at(1), environment);
                if (!isInteger(left) || !isInteger(right)) {
                    throw std::runtime_error(
                        "integer division received a non-integer value");
                }
                storeResult(instruction,
                    typedIntegerBinary(
                        op, left, right, instruction.resultType.kind),
                    environment);
                ++ip;
                continue;
            }
            const RuntimeValue value =
                numericBinary(
                    instruction,
                    environment,
                    [](
                        double left,
                        double right
                    ) {
                        return left / right;
                    }
                );

            storeResult(
                instruction,
                value,
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Mod) {

            if (zplus::semantic::isIntegerType(
                    instruction.resultType.kind)) {
                const auto left = resolveValue(instruction.operands.at(0), environment);
                const auto right = resolveValue(instruction.operands.at(1), environment);
                if (!isInteger(left) || !isInteger(right)) {
                    throw std::runtime_error(
                        "integer remainder received a non-integer value");
                }
                storeResult(instruction,
                    typedIntegerBinary(
                        op, left, right, instruction.resultType.kind),
                    environment);
                ++ip;
                continue;
            }
            const RuntimeValue value =
                numericBinary(
                    instruction,
                    environment,
                    [](
                        double left,
                        double right
                    ) {

                        if (right == 0.0) {

                            throw std::runtime_error(
                                "modulo by zero"
                            );
                        }

                        return std::fmod(
                            left,
                            right
                        );
                    }
                );

            storeResult(
                instruction,
                value,
                environment
            );

            ++ip;
            continue;
        }


        if (
            op == Opcode::CmpEq ||
            op == Opcode::CmpNe ||
            op == Opcode::CmpLt ||
            op == Opcode::CmpLe ||
            op == Opcode::CmpGt ||
            op == Opcode::CmpGe
        ) {

            if (instruction.operands.size() < 2) {

                throw std::runtime_error(
                    std::string(zplus::ir::opcodeToString(op)) +
                    " requires two operands"
                );
            }


            const RuntimeValue left =
                resolveValue(
                    instruction.operands[0],
                    environment
                );

            const RuntimeValue right =
                resolveValue(
                    instruction.operands[1],
                    environment
                );


            bool comparison = false;

            const auto leftType = instruction.operands[0].type.kind;
            const auto rightType = instruction.operands[1].type.kind;
            if ((leftType == zplus::semantic::TypeKind::Pointer ||
                 leftType == zplus::semantic::TypeKind::Null) &&
                (rightType == zplus::semantic::TypeKind::Pointer ||
                 rightType == zplus::semantic::TypeKind::Null)) {
                if (op != Opcode::CmpEq && op != Opcode::CmpNe) {
                    throw std::runtime_error(
                        "relational pointer comparison is not supported");
                }
                const auto leftAddress = rawPointerAddress(left);
                const auto rightAddress = rawPointerAddress(right);
                comparison = op == Opcode::CmpEq
                    ? leftAddress == rightAddress
                    : leftAddress != rightAddress;
            } else if (isInteger(left) && isInteger(right)) {
                const auto common = zplus::semantic::commonIntegerType(
                    runtimeIntegerType(left, instruction.operands[0].type),
                    runtimeIntegerType(right, instruction.operands[1].type));
                if (!zplus::semantic::isIntegerType(common.kind)) {
                    throw std::runtime_error(
                        "cannot compare signed and unsigned integers without "
                        "an explicit conversion");
                }
                const std::uint64_t leftBits =
                    promoteIntegerBits(left, common.kind);
                const std::uint64_t rightBits =
                    promoteIntegerBits(right, common.kind);
                if (zplus::semantic::isSignedIntegerType(common.kind)) {
                    const std::int64_t l =
                        signedInteger(makeFixedInteger(leftBits, common.kind));
                    const std::int64_t r =
                        signedInteger(makeFixedInteger(rightBits, common.kind));
                    if (op == Opcode::CmpEq) comparison = l == r;
                    else if (op == Opcode::CmpNe) comparison = l != r;
                    else if (op == Opcode::CmpLt) comparison = l < r;
                    else if (op == Opcode::CmpLe) comparison = l <= r;
                    else if (op == Opcode::CmpGt) comparison = l > r;
                    else comparison = l >= r;
                } else {
                    if (op == Opcode::CmpEq) comparison = leftBits == rightBits;
                    else if (op == Opcode::CmpNe) comparison = leftBits != rightBits;
                    else if (op == Opcode::CmpLt) comparison = leftBits < rightBits;
                    else if (op == Opcode::CmpLe) comparison = leftBits <= rightBits;
                    else if (op == Opcode::CmpGt) comparison = leftBits > rightBits;
                    else comparison = leftBits >= rightBits;
                }
            } else if (
                (isNumber(left) || isInteger(left)) &&
                (isNumber(right) || isInteger(right))
            ) {

                const double l =
                    toNumber(left);

                const double r =
                    toNumber(right);


                if (op == Opcode::CmpEq)
                    comparison = l == r;

                else if (op == Opcode::CmpNe)
                    comparison = l != r;

                else if (op == Opcode::CmpLt)
                    comparison = l < r;

                else if (op == Opcode::CmpLe)
                    comparison = l <= r;

                else if (op == Opcode::CmpGt)
                    comparison = l > r;

                else
                    comparison = l >= r;

            } else if (isStruct(left) || isStruct(right)) {
                if (op != Opcode::CmpEq && op != Opcode::CmpNe) {
                    throw std::runtime_error(
                        "relational comparison is not supported for structs");
                }
                const bool sameObject = isStruct(left) && isStruct(right) &&
                    std::get<RuntimeStructPtr>(left) ==
                        std::get<RuntimeStructPtr>(right);
                comparison = op == Opcode::CmpEq ? sameObject : !sameObject;
            } else {
                const std::string l =
                    valueToString(left);

                const std::string r =
                    valueToString(right);


                if (op == Opcode::CmpEq)
                    comparison = l == r;

                else if (op == Opcode::CmpNe)
                    comparison = l != r;

                else if (op == Opcode::CmpLt)
                    comparison = l < r;

                else if (op == Opcode::CmpLe)
                    comparison = l <= r;

                else if (op == Opcode::CmpGt)
                    comparison = l > r;

                else
                    comparison = l >= r;
            }


            storeResult(
                instruction,
                comparison,
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::And) {

            const RuntimeValue left =
                resolveValue(
                    instruction.operands.at(0),
                    environment
                );

            const RuntimeValue right =
                resolveValue(
                    instruction.operands.at(1),
                    environment
                );

            storeResult(
                instruction,
                toBool(left) &&
                toBool(right),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Or) {

            const RuntimeValue left =
                resolveValue(
                    instruction.operands.at(0),
                    environment
                );

            const RuntimeValue right =
                resolveValue(
                    instruction.operands.at(1),
                    environment
                );

            storeResult(
                instruction,
                toBool(left) ||
                toBool(right),
                environment
            );

            ++ip;
            continue;
        }


        if (
            op == Opcode::BitAnd ||
            op == Opcode::BitOr ||
            op == Opcode::BitXor ||
            op == Opcode::ShiftLeft ||
            op == Opcode::ShiftRight
        ) {

            const RuntimeValue left =
                resolveValue(instruction.operands.at(0), environment);
            const RuntimeValue right =
                resolveValue(instruction.operands.at(1), environment);
            if (instruction.resultType.kind !=
                    zplus::semantic::TypeKind::Int &&
                zplus::semantic::isIntegerType(
                    instruction.resultType.kind)) {
                storeResult(instruction,
                    fixedIntegerBinary(
                        op, left, right, instruction.resultType.kind),
                    environment);
            } else {
                const std::int64_t bitwiseResult = applyBitwise(
                    op, toBitwiseInteger(left), toBitwiseInteger(right));
                storeResult(instruction,
                    instruction.resultType.kind ==
                            zplus::semantic::TypeKind::Int
                        ? RuntimeValue(bitwiseResult)
                        : RuntimeValue(static_cast<double>(bitwiseResult)),
                    environment);
            }

            ++ip;
            continue;
        }


        if (op == Opcode::Pos) {
            const RuntimeValue value =
                resolveValue(instruction.operands.at(0), environment);

            storeResult(
                instruction,
                zplus::semantic::isIntegerType(instruction.resultType.kind)
                    ? value
                    : RuntimeValue(toNumber(value)),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Neg) {
            const RuntimeValue source =
                resolveValue(instruction.operands.at(0), environment);
            RuntimeValue negated;
            if (instruction.resultType.kind ==
                zplus::semantic::TypeKind::Int) {
                negated = std::bit_cast<std::int64_t>(
                    std::uint64_t{0} - integerBits(source));
            } else if (zplus::semantic::isIntegerType(
                           instruction.resultType.kind)) {
                negated = makeFixedInteger(
                    std::uint64_t{0} -
                        promoteIntegerBits(source,
                                           instruction.resultType.kind),
                    instruction.resultType.kind);
            } else {
                negated = -toNumber(source);
            }

            storeResult(
                instruction,
                std::move(negated),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Not) {

            storeResult(
                instruction,
                !toBool(
                    resolveValue(
                        instruction.operands.at(0),
                        environment
                    )
                ),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::BitNot) {

            const RuntimeValue source = resolveValue(
                instruction.operands.at(0), environment);

            storeResult(
                instruction,
                instruction.resultType.kind ==
                        zplus::semantic::TypeKind::Int
                    ? RuntimeValue(~signedInteger(source))
                    : zplus::semantic::isIntegerType(
                          instruction.resultType.kind)
                        ? makeFixedInteger(
                              ~promoteIntegerBits(
                                  source, instruction.resultType.kind),
                              instruction.resultType.kind)
                        : RuntimeValue(static_cast<double>(
                              ~toBitwiseInteger(source))),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Dec) {

            if (instruction.operands.empty()) {

                throw std::runtime_error(
                    "dec requires an operand"
                );
            }

            const RuntimeValue value =
                resolveValue(
                    instruction.operands[0],
                    environment
                );

            if (isInteger(value)) {
                const auto type = runtimeIntegerType(value);
                const RuntimeValue one = type.kind ==
                        zplus::semantic::TypeKind::Int
                    ? RuntimeValue(std::int64_t{1})
                    : makeFixedInteger(1, type.kind);
                storeVariable(
                    environment, instruction.operands[0],
                    typedIntegerBinary(
                        Opcode::Sub, value, one, type.kind));
            } else {
                storeVariable(
                    environment, instruction.operands[0],
                    toNumber(value) - 1.0);
            }

            ++ip;
            continue;
        }


        if (
            op == Opcode::PreInc ||
            op == Opcode::PostInc
        ) {

            const RuntimeValue oldValue = resolveValue(
                instruction.operands.at(0), environment);
            RuntimeValue newValue;
            if (isInteger(oldValue)) {
                const auto type = runtimeIntegerType(oldValue);
                const RuntimeValue one = type.kind ==
                        zplus::semantic::TypeKind::Int
                    ? RuntimeValue(std::int64_t{1})
                    : makeFixedInteger(1, type.kind);
                newValue = typedIntegerBinary(
                    Opcode::Add, oldValue, one, type.kind);
            } else {
                newValue = toNumber(oldValue) + 1.0;
            }
            storeVariable(environment, instruction.operands.at(0), newValue);
            storeResult(instruction,
                op == Opcode::PreInc ? newValue : oldValue,
                environment);

            ++ip;
            continue;
        }


        if (
            op == Opcode::PreDec ||
            op == Opcode::PostDec
        ) {

            const RuntimeValue oldValue = resolveValue(
                instruction.operands.at(0), environment);
            RuntimeValue newValue;
            if (isInteger(oldValue)) {
                const auto type = runtimeIntegerType(oldValue);
                const RuntimeValue one = type.kind ==
                        zplus::semantic::TypeKind::Int
                    ? RuntimeValue(std::int64_t{1})
                    : makeFixedInteger(1, type.kind);
                newValue = typedIntegerBinary(
                    Opcode::Sub, oldValue, one, type.kind);
            } else {
                newValue = toNumber(oldValue) - 1.0;
            }
            storeVariable(environment, instruction.operands.at(0), newValue);
            storeResult(instruction,
                op == Opcode::PreDec ? newValue : oldValue,
                environment);

            ++ip;
            continue;
        }


        if (
            op == Opcode::AddAssign ||
            op == Opcode::SubAssign ||
            op == Opcode::MulAssign ||
            op == Opcode::DivAssign ||
            op == Opcode::ModAssign
        ) {

            if (instruction.operands.size() < 2) {

                throw std::runtime_error(
                    std::string(zplus::ir::opcodeToString(op)) +
                    " requires target and value"
                );
            }


            const RuntimeValue left =
                resolveValue(
                    instruction.operands[0],
                    environment
                );

            const RuntimeValue right =
                resolveValue(
                    instruction.operands[1],
                    environment
                );


            RuntimeValue newValue;

            if (isInteger(left) && isInteger(right)) {
                Opcode integerOp = Opcode::Add;
                if (op == Opcode::SubAssign) integerOp = Opcode::Sub;
                else if (op == Opcode::MulAssign) integerOp = Opcode::Mul;
                else if (op == Opcode::DivAssign) integerOp = Opcode::Div;
                else if (op == Opcode::ModAssign) integerOp = Opcode::Mod;
                const auto type = runtimeIntegerType(
                    left, instruction.operands[0].type);
                newValue = typedIntegerBinary(
                    integerOp, left, right, type.kind);
                storeVariable(environment, instruction.operands[0], newValue);
                ++ip;
                continue;
            }

            if (op == Opcode::AddAssign) {

                if (
                    isString(left) ||
                    isString(right)
                ) {

                    newValue =
                        managedHeap().makeString(
                            valueToString(left) + valueToString(right)
                        );

                } else {

                    newValue =
                        toNumber(left) +
                        toNumber(right);
                }

            } else if (op == Opcode::SubAssign) {

                newValue =
                    toNumber(left) -
                    toNumber(right);

            } else if (op == Opcode::MulAssign) {

                newValue =
                    toNumber(left) *
                    toNumber(right);

            } else if (op == Opcode::DivAssign) {

                const double divisor =
                    toNumber(right);

                newValue =
                    toNumber(left) /
                    divisor;

            } else {

                const double divisor =
                    toNumber(right);

                if (divisor == 0.0) {

                    throw std::runtime_error(
                        "modulo by zero"
                    );
                }

                newValue =
                    std::fmod(
                        toNumber(left),
                        divisor
                    );
            }


            storeVariable(environment, instruction.operands[0], newValue);

            ++ip;
            continue;
        }


        if (
            op == Opcode::AndAssign ||
            op == Opcode::OrAssign ||
            op == Opcode::XorAssign ||
            op == Opcode::ShiftLeftAssign ||
            op == Opcode::ShiftRightAssign
        ) {
            const RuntimeValue left = resolveValue(
                instruction.operands.at(0), environment);
            const RuntimeValue right = resolveValue(
                instruction.operands.at(1), environment);
            if (isInteger(left) && isInteger(right)) {
                const auto type = runtimeIntegerType(
                    left, instruction.operands[0].type);
                const Opcode fixedOp = op == Opcode::AndAssign
                    ? Opcode::BitAnd
                    : op == Opcode::OrAssign
                        ? Opcode::BitOr
                        : op == Opcode::XorAssign
                            ? Opcode::BitXor
                            : op == Opcode::ShiftLeftAssign
                                ? Opcode::ShiftLeft
                                : Opcode::ShiftRight;
                storeVariable(environment, instruction.operands[0],
                    typedIntegerBinary(
                        fixedOp, left, right, type.kind));
            } else {
                storeVariable(
                    environment,
                    instruction.operands[0],
                    static_cast<double>(applyBitwise(
                        op, toBitwiseInteger(left), toBitwiseInteger(right)))
                );
            }

            ++ip;
            continue;
        }


        if (op == Opcode::Call || op == Opcode::CallIndirect) {

            RuntimeValue callResult =
                executeCall(
                    module,
                    instruction,
                    environment
                );

            storeResult(
                instruction,
                std::move(callResult),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Select) {

            if (instruction.operands.size() < 3) {

                throw std::runtime_error(
                    "select requires condition, true value and false value"
                );
            }


            const bool condition =
                toBool(
                    resolveValue(
                        instruction.operands[0],
                        environment
                    )
                );


            storeResult(
                instruction,
                resolveValue(
                    condition
                        ? instruction.operands[1]
                        : instruction.operands[2],
                    environment
                ),
                environment
            );

            ++ip;
            continue;
        }


        if (op == Opcode::Branch) {

            if (instruction.operands.empty()) {

                throw std::runtime_error(
                    "br requires a target block"
                );
            }


            const std::string& target =
                instruction.operands[0].name;


            const zplus::ir::BasicBlock*
                targetBlock =
                    findBlock(
                        function,
                        target
                    );


            if (!targetBlock) {

                throw std::runtime_error(
                    "unknown basic block '" +
                    target +
                    "'"
                );
            }


            block =
                targetBlock;

            ip = 0;

            continue;
        }


        if (op == Opcode::ConditionalBranch) {

            if (instruction.operands.size() < 3) {

                throw std::runtime_error(
                    "condbr requires condition and two targets"
                );
            }


            const bool condition =
                toBool(
                    resolveValue(
                        instruction.operands[0],
                        environment
                    )
                );


            const std::string& target =
                condition
                    ? instruction.operands[1].name
                    : instruction.operands[2].name;


            const zplus::ir::BasicBlock*
                targetBlock =
                    findBlock(
                        function,
                        target
                    );


            if (!targetBlock) {

                throw std::runtime_error(
                    "unknown basic block '" +
                    target +
                    "'"
                );
            }


            block =
                targetBlock;

            ip = 0;

            continue;
        }


        if (op == Opcode::Switch) {

            if (instruction.operands.size() < 2) {

                throw std::runtime_error(
                    "switch requires a value and default target"
                );
            }


            const RuntimeValue switchValue =
                resolveValue(
                    instruction.operands[0],
                    environment
                );


            std::string target =
                instruction.operands.back().name;


            for (
                std::size_t i = 1;
                i + 1 < instruction.operands.size() - 1;
                i += 2
            ) {

                const RuntimeValue caseValue =
                    resolveValue(
                        instruction.operands[i],
                        environment
                    );


                bool equal = false;

                if (isStruct(switchValue) || isStruct(caseValue)) {
                    equal = isStruct(switchValue) && isStruct(caseValue) &&
                        std::get<RuntimeStructPtr>(switchValue) ==
                            std::get<RuntimeStructPtr>(caseValue);
                } else if (
                    isNumber(switchValue) &&
                    isNumber(caseValue)
                ) {

                    equal =
                        toNumber(switchValue) ==
                        toNumber(caseValue);

                } else {

                    equal =
                        valueToString(switchValue) ==
                        valueToString(caseValue);
                }


                if (equal) {

                    target =
                        instruction.operands[
                            i + 1
                        ].name;

                    break;
                }
            }


            const zplus::ir::BasicBlock*
                targetBlock =
                    findBlock(
                        function,
                        target
                    );


            if (!targetBlock) {

                throw std::runtime_error(
                    "unknown switch block '" +
                    target +
                    "'"
                );
            }


            block =
                targetBlock;

            ip = 0;

            continue;
        }


        if (op == Opcode::Ret) {

            runDeferredTo(0);
            deferScopeMarks.clear();
            result.returned = true;


            if (!instruction.operands.empty()) {
                RuntimeValue returned =
                    resolveValue(instruction.operands[0], environment);
                if (isNativeAggregateType(module, function.returnType)) {
                    const std::size_t size =
                        nativeAggregateSize(module, function.returnType);
                    RuntimeNativeAggregateStorage storage;
                    if (const auto* aggregate =
                            std::get_if<RuntimeNativeAggregateStorage>(&returned)) {
                        storage.bytes = aggregate->bytes;
                    } else {
                        storage.bytes =
                            readRuntimeBytes(rawPointerAddress(returned), size);
                    }
                    result.value = std::move(storage);
                } else {
                    result.value = std::move(returned);
                }
            }


            return result;
        }


        if (op == Opcode::MemberPointer) {

            throw std::runtime_error(
                "runtime does not support IR opcode '" +
                std::string(zplus::ir::opcodeToString(op)) +
                "' yet"
            );
        }


        if (op == Opcode::Is) {
            if (instruction.operands.size() != 2) {
                throw std::runtime_error("'is' requires a value and a type name");
            }
            const RuntimeValue value =
                resolveValue(instruction.operands[0], environment);
            const RuntimeValue typeName =
                resolveValue(instruction.operands[1], environment);
            const bool matches =
                isStruct(value) && isString(typeName) &&
                std::get<RuntimeStructPtr>(value)->typeName ==
                    stringValue(typeName);

            storeResult(
                instruction,
                matches,
                environment
            );

            ++ip;
            continue;
        }

        if (op == Opcode::ClosureCreate) {
            if (instruction.operands.empty()) {
                throw std::runtime_error("closure_create requires a function name");
            }
            std::vector<RuntimeValue> captures;
            captures.reserve(instruction.operands.size() - 1);
            for (std::size_t index = 1;
                 index < instruction.operands.size(); ++index) {
                captures.push_back(
                    resolveValue(instruction.operands[index], environment));
            }
            RuntimeClosurePtr closure = managedHeap().makeClosure(
                instruction.operands.front().name,
                captures);
            storeResult(instruction, closure, environment);
            ++ip;
            continue;
        }

        if (op == Opcode::FunctionRef) {
            if (instruction.operands.empty()) {
                throw std::runtime_error("function_ref requires a function name");
            }
            const std::string& name = instruction.operands.front().name;
            storeResult(
                instruction,
                managedHeap().makeFunction(name),
                environment
            );
            ++ip;
            continue;
        }


        throw std::runtime_error(
            "unknown IR opcode '" +
            std::string(zplus::ir::opcodeToString(op)) +
            "'"
        );
        } catch (const std::exception&) {
            std::exception_ptr pendingError = std::current_exception();
            bool handled = false;
            while (!exceptionHandlers.empty()) {
                const ExceptionHandler handler =
                    std::move(exceptionHandlers.back());
                exceptionHandlers.pop_back();
                try {
                    while (deferScopeMarks.size() > handler.deferScopeDepth) {
                        const std::size_t targetDepth = deferScopeMarks.back();
                        deferScopeMarks.pop_back();
                        runDeferredTo(targetDepth);
                    }
                    runDeferredTo(handler.deferredCallDepth);
                } catch (...) {
                    pendingError = std::current_exception();
                    continue;
                }

                std::string message;
                try {
                    std::rethrow_exception(pendingError);
                } catch (const std::exception& pendingException) {
                    message = pendingException.what();
                } catch (...) {
                    message = "unknown error";
                }
                RuntimeValue errorMessage = managedHeap().makeString(message);
                const std::array<RuntimeValue, 1> roots{errorMessage};
                auto* errorObject = managedHeap().makeStruct(
                    "Error",
                    {{"message", std::move(errorMessage)}},
                    roots
                );
                storeVariable(
                    environment,
                    handler.errorBinding,
                    RuntimeStructPtr{errorObject}
                );

                const auto target = std::find_if(
                    function.blocks.begin(),
                    function.blocks.end(),
                    [&handler](const zplus::ir::BasicBlock& candidate) {
                        return candidate.label == handler.blockLabel;
                    }
                );
                if (target == function.blocks.end()) {
                    throw std::runtime_error(
                        "exception handler block '" + handler.blockLabel +
                        "' does not exist");
                }
                block = &*target;
                ip = 0;
                handled = true;
                break;
            }

            if (!handled) {
                runDeferredTo(0);
                deferScopeMarks.clear();
                std::rethrow_exception(pendingError);
            }
        }
    }


    return result;
}


int Runtime::execute(
    const zplus::ir::Module& module,
    const std::vector<std::string>& arguments
) {
    const auto diagnostics = zplus::ir::verifyModule(module);
    if (!diagnostics.empty()) {
        const auto& diagnostic = diagnostics.front();
        throw std::runtime_error(
            "invalid IR (" + diagnostic.code + "): " + diagnostic.message);
    }

    RuntimeContextScope context;
    runtimePointerTable.reset();
    runtimeFrames.clear();
    activeRuntimeEnvironments.clear();
    activeRuntimeLocation = {};
    zplus::stdlib::setProcessArguments(arguments);
    initialize();

    ManagedHeap heap;
    ManagedHeapScope heapScope(heap);
    struct HttpServerShutdown {
        ~HttpServerShutdown() { zplus::http::shutdownServers(); }
    };
    [[maybe_unused]] const HttpServerShutdown httpServerShutdown;
    struct SQLiteShutdown {
        ~SQLiteShutdown() { zplus::sqlite::shutdownDatabases(); }
    };
    [[maybe_unused]] const SQLiteShutdown sqliteShutdown;

    try {
        Environment globals;
        globals.prepareSlots(module.runtimeGlobalSlotCount);
        globals.globals = &globals;
        RuntimePointerLifetimeScope globalPointerLifetime(globals);
        EnvironmentRootScope globalsRoot(globals);
        if (const auto* initializer =
                module.findFunction(zplus::ir::kModuleInitializerName)) {
            const ExecutionResult initialization =
                executeFunction(module, *initializer, {}, &globals);
            if (initialization.status != 0) {
                return initialization.status;
            }
        }

        const zplus::ir::Function* entry =
            module.findFunction("main");

        if (!entry) {
            entry = module.findFunction(zplus::ir::kTopLevelEntryName);
        }

        if (!entry) {
            entry = module.findFunction("start");
        }

        if (!entry && !module.functions.empty()) {
            entry = &module.functions.front();
        }

        if (!entry) {
            return 0;
        }

        const ExecutionResult result =
            executeFunction(module, *entry, {}, &globals);
        if (entry->name == "main" &&
            entry->returnType.kind == zplus::semantic::TypeKind::Int) {
            const auto* exitCode = std::get_if<std::int64_t>(&result.value);
            if (!exitCode) {
                throw std::runtime_error(
                    "entry function 'main' did not return an integer");
            }
            return static_cast<int>(*exitCode);
        }
        if (entry->name == "main" &&
            entry->returnType.kind == zplus::semantic::TypeKind::Number) {
            const auto* exitCode = std::get_if<double>(&result.value);
            if (!exitCode) {
                throw std::runtime_error(
                    "entry function 'main' did not return a number");
            }
            const double truncatedExitCode = std::trunc(*exitCode);
            if (!std::isfinite(truncatedExitCode) ||
                truncatedExitCode < std::numeric_limits<int>::min() ||
                truncatedExitCode > std::numeric_limits<int>::max()) {
                return std::numeric_limits<int>::min();
            }
            return static_cast<int>(truncatedExitCode);
        }
        return result.status;
    } catch (const std::exception& error) {
        std::vector<zplus::runtime::RuntimeStackFrame> frames;
        frames.reserve(runtimeFrames.size());
        for (auto frame = runtimeFrames.rbegin();
             frame != runtimeFrames.rend(); ++frame) {
            const auto& function = **frame;
            frames.push_back({
                function.name,
                function.location.sourceFile,
                function.location.line,
                function.location.column
            });
        }
        std::vector<std::string> sourceFiles;
        const auto addSourceFile = [&](const std::string& sourceFile) {
            if (!sourceFile.empty() &&
                std::find(sourceFiles.begin(), sourceFiles.end(), sourceFile) ==
                    sourceFiles.end()) {
                sourceFiles.push_back(sourceFile);
            }
        };
        for (const zplus::ir::Function& function : module.functions) {
            addSourceFile(function.location.sourceFile);
            for (const auto& block : function.blocks) {
                for (const zplus::ir::Instruction& instruction :
                     block.instructions) {
                    addSourceFile(instruction.location.sourceFile);
                }
            }
        }
        throw zplus::runtime::RuntimeDiagnostic(
            error.what(), activeRuntimeLocation, std::move(frames),
            std::move(sourceFiles));
    }
}


void Runtime::initialize() {
}


int execute(const zplus::ir::Module& module) {
    Runtime runtime;
    return runtime.execute(module);
}


int executeBytecode(
    const std::string& bytecode
) {

    zplus::ir::Module module;

    module.name =
        "bytecode";


    zplus::ir::Function& function =
        module.createFunction("main");


    zplus::ir::BasicBlock* currentBlock =
        nullptr;


    std::istringstream input(
        bytecode
    );


    std::string line;


    while (
        std::getline(
            input,
            line
        )
    ) {

        if (line.empty()) {
            continue;
        }


        std::istringstream parser(
            line
        );


        std::string first;

        parser >> first;


        if (first.empty()) {
            continue;
        }


        if (first == "block") {

            std::string label;

            parser >> label;


            if (label.empty()) {

                throw std::runtime_error(
                    "bytecode block has no label"
                );
            }


            currentBlock =
                &function.createBlock(
                    label
                );


            continue;
        }


        if (!currentBlock) {

            currentBlock =
                &function.createBlock(
                    "entry"
                );
        }


        const auto opcode = zplus::ir::opcodeFromString(first);
        if (!opcode) {
            throw std::runtime_error("unknown IR opcode '" + first + "'");
        }
        zplus::ir::Instruction instruction{*opcode};


        std::string token;


        while (parser >> token) {

            instruction.operands.emplace_back(
                token
            );
        }


        currentBlock->emit(
            std::move(instruction)
        );
    }


    return execute(module);
}

} // namespace zplus::runtime
