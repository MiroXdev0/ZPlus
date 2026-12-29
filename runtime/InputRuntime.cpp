#include "Input.hpp"
#include "Json.hpp"
#include "NumericFormat.hpp"
#include "SQLite.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <limits>
#include <mutex>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#if defined(_WIN32)
#include <malloc.h>
#endif

#if defined(_WIN32)
#define ZPLUS_INPUT_API extern "C" __declspec(dllexport)
#else
#define ZPLUS_INPUT_API extern "C" __attribute__((visibility("default")))
#endif

namespace {

std::mutex inputMutex;
std::vector<std::unique_ptr<std::string>> retainedStrings;
thread_local std::string transientLine;
std::uintptr_t* exceptionSlot = nullptr;
std::string exceptionMessage;
std::string exceptionContext;

struct ManagedInputString {
    std::string value;
    std::size_t managedBytes = 0;
    bool marked = false;
};

struct ManagedInputArray {
    std::vector<std::uintptr_t> elements;
    std::size_t managedBytes = 0;
    bool marked = false;
};

struct ManagedInputStruct {
    std::size_t typeId = 0;
    std::vector<std::uintptr_t> fields;
    std::size_t managedBytes = 0;
    bool marked = false;
};

struct ManagedInputClosure {
    std::size_t functionIndex = 0;
    std::vector<std::uintptr_t> captures;
    std::size_t managedBytes = 0;
    bool marked = false;
};

struct RootRange {
    const std::uintptr_t* slots = nullptr;
    std::size_t count = 0;
    const std::uint8_t* mask = nullptr;
};

std::mutex managedMemoryMutex;
std::unordered_map<const char*, std::unique_ptr<ManagedInputString>> managedStrings;
std::unordered_map<ManagedInputArray*, std::unique_ptr<ManagedInputArray>> managedArrays;
std::unordered_map<ManagedInputStruct*, std::unique_ptr<ManagedInputStruct>> managedStructs;
std::unordered_map<ManagedInputClosure*, std::unique_ptr<ManagedInputClosure>> managedClosures;
std::vector<RootRange> managedRoots;
std::size_t managedBytes = 0;
std::size_t collectionCount = 0;
std::size_t minimumCollectionThreshold = 64 * 1024;
std::size_t nextCollectionThreshold = 64 * 1024;
constexpr std::size_t maximumCollectionThreshold = 1ULL << 40;

struct RawAllocationRecord {
    std::size_t size = 0;
    std::size_t alignment = alignof(std::max_align_t);
    bool aligned = false;
};
std::mutex rawAllocationMutex;
std::unordered_map<void*, RawAllocationRecord> rawAllocations;

void reportFailure(const char* message) noexcept {
    if (exceptionSlot) {
        try {
            exceptionMessage = std::string("error[E6001]: ") +
                (message ? message : "unknown terminal input failure") +
                exceptionContext;
            *exceptionSlot = reinterpret_cast<std::uintptr_t>(exceptionMessage.c_str());
            return;
        } catch (...) {
            *exceptionSlot = reinterpret_cast<std::uintptr_t>(
                "native Z+ terminal input failure");
            return;
        }
    }

    std::fprintf(stderr, "native Z+ terminal input error: %s\n",
                 message ? message : "unknown failure");
    std::fflush(stderr);
    std::exit(EXIT_FAILURE);
}

template<typename Result, typename Function>
Result guard(Function&& function) noexcept {
    try {
        return function();
    } catch (const std::exception& error) {
        reportFailure(error.what());
    } catch (...) {
        reportFailure("unknown terminal input failure");
    }
    return Result{};
}

const char* retain(std::string value) {
    auto string = std::make_unique<std::string>(std::move(value));
    const char* result = string->c_str();
    retainedStrings.push_back(std::move(string));
    return result;
}

std::string readRequiredLine(const char* function) {
    zplus::runtime::input::ensureUtf8ConsoleInput();
    std::optional<std::string> line = zplus::runtime::input::readLine(std::cin);
    if (!line) {
        throw std::runtime_error(std::string(function) + ": end of input");
    }
    return std::move(*line);
}

void writePrompt(const char* prompt) {
    if (prompt) {
        zplus::runtime::input::writePrompt(std::cout, std::string_view(prompt));
    }
}

std::string readRequiredLine(const char* function, const char* prompt) {
    writePrompt(prompt);
    return readRequiredLine(function);
}

void markManagedValueLocked(
    std::uintptr_t value,
    std::vector<ManagedInputArray*>& pendingArrays,
    std::vector<ManagedInputStruct*>& pendingStructs,
    std::vector<ManagedInputClosure*>& pendingClosures
) {
    const auto* string = reinterpret_cast<const char*>(value);
    if (const auto found = managedStrings.find(string);
        found != managedStrings.end()) {
        found->second->marked = true;
        return;
    }

    auto* array = reinterpret_cast<ManagedInputArray*>(value);
    if (const auto found = managedArrays.find(array);
        found != managedArrays.end() && !found->second->marked) {
        found->second->marked = true;
        pendingArrays.push_back(array);
    }

    auto* closure = reinterpret_cast<ManagedInputClosure*>(value);
    if (const auto found = managedClosures.find(closure);
        found != managedClosures.end() && !found->second->marked) {
        found->second->marked = true;
        pendingClosures.push_back(closure);
    }

    auto* structure = reinterpret_cast<ManagedInputStruct*>(value);
    if (const auto found = managedStructs.find(structure);
        found != managedStructs.end() && !found->second->marked) {
        found->second->marked = true;
        pendingStructs.push_back(structure);
    }
}

std::size_t collectManagedStringsLocked() {
    std::vector<ManagedInputArray*> pendingArrays;
    std::vector<ManagedInputStruct*> pendingStructs;
    std::vector<ManagedInputClosure*> pendingClosures;
    for (const RootRange& range : managedRoots) {
        for (std::size_t index = 0; index < range.count; ++index) {
            if (range.mask && range.mask[index] == 0) continue;
            markManagedValueLocked(
                range.slots[index], pendingArrays, pendingStructs,
                pendingClosures);
        }
    }
    while (!pendingArrays.empty() || !pendingStructs.empty() ||
           !pendingClosures.empty()) {
        if (!pendingArrays.empty()) {
            ManagedInputArray* array = pendingArrays.back();
            pendingArrays.pop_back();
            for (const std::uintptr_t element : array->elements) {
                markManagedValueLocked(
                    element, pendingArrays, pendingStructs, pendingClosures);
            }
        } else if (!pendingStructs.empty()) {
            ManagedInputStruct* structure = pendingStructs.back();
            pendingStructs.pop_back();
            for (const std::uintptr_t field : structure->fields) {
                markManagedValueLocked(
                    field, pendingArrays, pendingStructs, pendingClosures);
            }
        } else {
            ManagedInputClosure* closure = pendingClosures.back();
            pendingClosures.pop_back();
            for (const std::uintptr_t capture : closure->captures) {
                markManagedValueLocked(
                    capture, pendingArrays, pendingStructs, pendingClosures);
            }
        }
    }

    std::size_t reclaimed = 0;
    auto current = managedStrings.begin();
    while (current != managedStrings.end()) {
        ManagedInputString& value = *current->second;
        if (!value.marked) {
            managedBytes -= value.managedBytes;
            current = managedStrings.erase(current);
            ++reclaimed;
        } else {
            value.marked = false;
            ++current;
        }
    }
    auto currentArray = managedArrays.begin();
    while (currentArray != managedArrays.end()) {
        ManagedInputArray& value = *currentArray->second;
        if (!value.marked) {
            managedBytes -= value.managedBytes;
            currentArray = managedArrays.erase(currentArray);
            ++reclaimed;
        } else {
            value.marked = false;
            ++currentArray;
        }
    }
    auto currentStruct = managedStructs.begin();
    while (currentStruct != managedStructs.end()) {
        ManagedInputStruct& value = *currentStruct->second;
        if (!value.marked) {
            managedBytes -= value.managedBytes;
            currentStruct = managedStructs.erase(currentStruct);
            ++reclaimed;
        } else {
            value.marked = false;
            ++currentStruct;
        }
    }
    auto currentClosure = managedClosures.begin();
    while (currentClosure != managedClosures.end()) {
        ManagedInputClosure& value = *currentClosure->second;
        if (!value.marked) {
            managedBytes -= value.managedBytes;
            currentClosure = managedClosures.erase(currentClosure);
            ++reclaimed;
        } else {
            value.marked = false;
            ++currentClosure;
        }
    }
    nextCollectionThreshold = std::max(
        minimumCollectionThreshold,
        managedBytes > std::numeric_limits<std::size_t>::max() / 2
            ? std::numeric_limits<std::size_t>::max()
            : managedBytes * 2);
    ++collectionCount;
    return reclaimed;
}

const char* allocateManagedString(std::string value) {
    std::lock_guard lock(managedMemoryMutex);
    if (managedBytes >= nextCollectionThreshold) {
        collectManagedStringsLocked();
    }

    auto object = std::make_unique<ManagedInputString>();
    object->value = std::move(value);
    if (object->value.capacity() >
        std::numeric_limits<std::size_t>::max() - sizeof(ManagedInputString)) {
        throw std::overflow_error("managed input string size overflow");
    }
    object->managedBytes = sizeof(ManagedInputString) + object->value.capacity();
    if (object->managedBytes >
        std::numeric_limits<std::size_t>::max() - managedBytes) {
        throw std::overflow_error("managed input heap size overflow");
    }
    const char* data = object->value.c_str();
    const std::size_t objectBytes = object->managedBytes;
    managedStrings.emplace(data, std::move(object));
    managedBytes += objectBytes;
    return data;
}

class TemporaryRootRange {
public:
    TemporaryRootRange(const std::uintptr_t* slots, std::size_t count) {
        if (count != 0) managedRoots.push_back({slots, count, nullptr});
        active_ = count != 0;
    }

    ~TemporaryRootRange() {
        if (active_) managedRoots.pop_back();
    }

    TemporaryRootRange(const TemporaryRootRange&) = delete;
    TemporaryRootRange& operator=(const TemporaryRootRange&) = delete;

private:
    bool active_ = false;
};

std::uintptr_t allocateManagedArray(
    const std::uintptr_t* elements,
    std::size_t count
) {
    if (count != 0 && !elements) {
        throw std::invalid_argument("array elements must not be null");
    }
    std::lock_guard lock(managedMemoryMutex);
    TemporaryRootRange roots(elements, count);
    if (managedBytes >= nextCollectionThreshold) {
        collectManagedStringsLocked();
    }

    auto object = std::make_unique<ManagedInputArray>();
    if (count > object->elements.max_size()) {
        throw std::length_error("array is too large");
    }
    if (count != 0) object->elements.assign(elements, elements + count);
    if (object->elements.capacity() >
        (std::numeric_limits<std::size_t>::max() - sizeof(ManagedInputArray)) /
            sizeof(std::uintptr_t)) {
        throw std::overflow_error("managed array size overflow");
    }
    object->managedBytes = sizeof(ManagedInputArray) +
        object->elements.capacity() * sizeof(std::uintptr_t);
    if (object->managedBytes >
        std::numeric_limits<std::size_t>::max() - managedBytes) {
        throw std::overflow_error("managed heap size overflow");
    }
    ManagedInputArray* address = object.get();
    const std::size_t allocatedBytes = object->managedBytes;
    const auto [_, inserted] = managedArrays.emplace(address, std::move(object));
    if (!inserted) throw std::logic_error("duplicate managed array allocation");
    managedBytes += allocatedBytes;
    return reinterpret_cast<std::uintptr_t>(address);
}

ManagedInputArray& checkedArrayLocked(std::uintptr_t handle) {
    auto* address = reinterpret_cast<ManagedInputArray*>(handle);
    const auto found = managedArrays.find(address);
    if (found == managedArrays.end()) {
        throw std::invalid_argument("array operation requires a valid array value");
    }
    return *found->second;
}

std::uintptr_t allocateManagedStruct(
    std::size_t typeId,
    const std::uintptr_t* fields,
    std::size_t count
) {
    if (typeId == 0) throw std::invalid_argument("struct type id must be positive");
    if (count != 0 && !fields) {
        throw std::invalid_argument("struct fields must not be null");
    }
    std::lock_guard lock(managedMemoryMutex);
    TemporaryRootRange roots(fields, count);
    if (managedBytes >= nextCollectionThreshold) {
        collectManagedStringsLocked();
    }

    auto object = std::make_unique<ManagedInputStruct>();
    object->typeId = typeId;
    if (count > object->fields.max_size()) {
        throw std::length_error("struct field count is too large");
    }
    if (count != 0) object->fields.assign(fields, fields + count);
    if (object->fields.capacity() >
        (std::numeric_limits<std::size_t>::max() - sizeof(ManagedInputStruct)) /
            sizeof(std::uintptr_t)) {
        throw std::overflow_error("managed struct size overflow");
    }
    object->managedBytes = sizeof(ManagedInputStruct) +
        object->fields.capacity() * sizeof(std::uintptr_t);
    if (object->managedBytes >
        std::numeric_limits<std::size_t>::max() - managedBytes) {
        throw std::overflow_error("managed heap size overflow");
    }
    ManagedInputStruct* address = object.get();
    const std::size_t allocatedBytes = object->managedBytes;
    const auto [_, inserted] = managedStructs.emplace(address, std::move(object));
    if (!inserted) throw std::logic_error("duplicate managed struct allocation");
    managedBytes += allocatedBytes;
    return reinterpret_cast<std::uintptr_t>(address);
}

ManagedInputStruct& checkedStructLocked(std::uintptr_t handle) {
    auto* address = reinterpret_cast<ManagedInputStruct*>(handle);
    const auto found = managedStructs.find(address);
    if (found == managedStructs.end()) {
        throw std::invalid_argument("member operation requires a valid struct value");
    }
    return *found->second;
}

std::uintptr_t allocateManagedClosure(
    std::size_t functionIndex,
    const std::uintptr_t* captures,
    std::size_t count
) {
    if (count != 0 && !captures) {
        throw std::invalid_argument("closure captures must not be null");
    }
    std::lock_guard lock(managedMemoryMutex);
    TemporaryRootRange roots(captures, count);
    if (managedBytes >= nextCollectionThreshold) {
        collectManagedStringsLocked();
    }

    auto object = std::make_unique<ManagedInputClosure>();
    object->functionIndex = functionIndex;
    if (count > object->captures.max_size()) {
        throw std::length_error("closure capture list is too large");
    }
    if (count != 0) object->captures.assign(captures, captures + count);
    if (object->captures.capacity() >
        (std::numeric_limits<std::size_t>::max() - sizeof(ManagedInputClosure)) /
            sizeof(std::uintptr_t)) {
        throw std::overflow_error("managed closure size overflow");
    }
    object->managedBytes = sizeof(ManagedInputClosure) +
        object->captures.capacity() * sizeof(std::uintptr_t);
    if (object->managedBytes >
        std::numeric_limits<std::size_t>::max() - managedBytes) {
        throw std::overflow_error("managed heap size overflow");
    }
    ManagedInputClosure* address = object.get();
    const std::size_t allocatedBytes = object->managedBytes;
    const auto [_, inserted] = managedClosures.emplace(address, std::move(object));
    if (!inserted) throw std::logic_error("duplicate managed closure allocation");
    managedBytes += allocatedBytes;
    return reinterpret_cast<std::uintptr_t>(address);
}

ManagedInputClosure& checkedClosureLocked(std::uintptr_t handle) {
    auto* address = reinterpret_cast<ManagedInputClosure*>(handle);
    const auto found = managedClosures.find(address);
    if (found == managedClosures.end()) {
        throw std::invalid_argument("function call requires a valid closure value");
    }
    return *found->second;
}

std::int64_t checkedArrayIndex(std::int64_t bits, std::size_t length) {
    const double value = std::bit_cast<double>(static_cast<std::uint64_t>(bits));
    if (!std::isfinite(value) || std::trunc(value) != value || value < 0.0 ||
        value >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        throw std::domain_error("array index must be a non-negative integer");
    }
    const auto index = static_cast<std::int64_t>(value);
    if (static_cast<std::uint64_t>(index) >= length) {
        throw std::out_of_range(
            "array index " + std::to_string(index) +
            " is out of bounds for array of length " + std::to_string(length));
    }
    return index;
}

std::size_t checkedArrayInsertionIndex(std::int64_t bits, std::size_t length) {
    const double value = std::bit_cast<double>(static_cast<std::uint64_t>(bits));
    if (!std::isfinite(value) || std::trunc(value) != value || value < 0.0 ||
        value >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        throw std::domain_error("array insertion index must be a non-negative integer");
    }
    const auto index = static_cast<std::uint64_t>(value);
    if (index > length) {
        throw std::out_of_range(
            "array insertion index is out of bounds for array of length " +
            std::to_string(length));
    }
    return static_cast<std::size_t>(index);
}

void ensureArrayCapacity(ManagedInputArray& array, std::size_t required) {
    if (required <= array.elements.capacity()) return;
    if (managedBytes >= nextCollectionThreshold) {
        collectManagedStringsLocked();
    }

    const std::size_t current = array.elements.capacity();
    const std::size_t grown = current == 0
        ? std::min<std::size_t>(4, array.elements.max_size())
        : current > array.elements.max_size() / 2
            ? array.elements.max_size()
            : current * 2;
    const std::size_t newCapacity = std::max(required, grown);
    std::vector<std::uintptr_t> expanded;
    expanded.reserve(newCapacity);
    if (expanded.capacity() >
        (std::numeric_limits<std::size_t>::max() - sizeof(ManagedInputArray)) /
            sizeof(std::uintptr_t)) {
        throw std::overflow_error("managed array size overflow");
    }
    const std::size_t newBytes = sizeof(ManagedInputArray) +
        expanded.capacity() * sizeof(std::uintptr_t);
    if (newBytes > array.managedBytes &&
        newBytes - array.managedBytes >
            std::numeric_limits<std::size_t>::max() - managedBytes) {
        throw std::overflow_error("managed heap size overflow");
    }
    expanded.insert(expanded.end(), array.elements.begin(), array.elements.end());
    array.elements.swap(expanded);
    managedBytes += newBytes - array.managedBytes;
    array.managedBytes = newBytes;
}

bool managedValuesEqualLocked(std::uintptr_t left, std::uintptr_t right) {
    const auto* leftString = reinterpret_cast<const char*>(left);
    const auto* rightString = reinterpret_cast<const char*>(right);
    const auto leftManaged = managedStrings.find(leftString);
    const auto rightManaged = managedStrings.find(rightString);
    if (leftManaged != managedStrings.end() && rightManaged != managedStrings.end()) {
        return leftManaged->second->value == rightManaged->second->value;
    }
    return left == right;
}

std::int64_t encodeNativeNumber(double value) {
    return std::bit_cast<std::int64_t>(value);
}

const char* readString(const char* prompt) {
    std::lock_guard lock(inputMutex);
    writePrompt(prompt);
    zplus::runtime::input::ensureUtf8ConsoleInput();
    std::optional<std::string> line = zplus::runtime::input::readLine(std::cin);
    return retain(line ? std::move(*line) : std::string{});
}

const char* readTransientString(const char* prompt) {
    std::lock_guard lock(inputMutex);
    writePrompt(prompt);
    zplus::runtime::input::ensureUtf8ConsoleInput();
    if (!zplus::runtime::input::readLine(std::cin, transientLine)) {
        transientLine.clear();
    }
    return transientLine.c_str();
}

const char* readManagedString(const char* prompt) {
    std::lock_guard lock(inputMutex);
    writePrompt(prompt);
    zplus::runtime::input::ensureUtf8ConsoleInput();
    std::string line;
    if (!zplus::runtime::input::readLine(std::cin, line)) line.clear();
    return allocateManagedString(std::move(line));
}

std::int64_t readNumber(const char* prompt) {
    std::lock_guard lock(inputMutex);
    return std::bit_cast<std::int64_t>(
        zplus::runtime::input::parseNumber(
            readRequiredLine("read_number", prompt)));
}

std::int64_t readTypedNumber(const char* prompt) {
    std::lock_guard lock(inputMutex);
    return std::bit_cast<std::int64_t>(
        zplus::runtime::input::parseNumber(
            readRequiredLine("read<number>", prompt), "read<number>"));
}

std::int64_t readInt(const char* prompt) {
    std::lock_guard lock(inputMutex);
    return zplus::runtime::input::parseInt64(
        readRequiredLine("read<int>", prompt));
}

std::int64_t readInteger(const char* prompt) {
    std::lock_guard lock(inputMutex);
    return std::bit_cast<std::int64_t>(
        zplus::runtime::input::parseInteger(
            readRequiredLine("read_integer", prompt)));
}

std::int64_t readBoolean(const char* prompt) {
    std::lock_guard lock(inputMutex);
    return zplus::runtime::input::parseBoolean(
        readRequiredLine("read_boolean", prompt)) ? 1 : 0;
}

std::int64_t readTypedBoolean(const char* prompt) {
    std::lock_guard lock(inputMutex);
    return zplus::runtime::input::parseBoolean(
        readRequiredLine("read<bool>", prompt), "read<bool>") ? 1 : 0;
}

} // namespace

ZPLUS_INPUT_API void zpi_set_exception_slot(std::uintptr_t* slot) noexcept {
    exceptionSlot = slot;
}

ZPLUS_INPUT_API void zpi_set_runtime_context(const char* context) noexcept {
    try {
        exceptionContext = context ? context : "";
    } catch (...) {
        exceptionContext.clear();
    }
}

ZPLUS_INPUT_API const char* zpi_read() noexcept {
    return guard<const char*>([] {
        return readString(nullptr);
    });
}

ZPLUS_INPUT_API const char* zpi_read_prompt(const char* prompt) noexcept {
    return guard<const char*>([prompt] { return readString(prompt); });
}

ZPLUS_INPUT_API const char* zpi_read_transient() noexcept {
    return guard<const char*>([] { return readTransientString(nullptr); });
}

ZPLUS_INPUT_API const char* zpi_read_transient_prompt(const char* prompt) noexcept {
    return guard<const char*>([prompt] { return readTransientString(prompt); });
}

ZPLUS_INPUT_API const char* zpi_read_managed() noexcept {
    return guard<const char*>([] { return readManagedString(nullptr); });
}

ZPLUS_INPUT_API const char* zpi_read_managed_prompt(const char* prompt) noexcept {
    return guard<const char*>([prompt] { return readManagedString(prompt); });
}

ZPLUS_INPUT_API const char* zpi_string_data(const char* value) noexcept {
    return guard<const char*>([value] {
        if (!value) throw std::invalid_argument("string must not be null");
        std::lock_guard lock(managedMemoryMutex);
        const auto found = managedStrings.find(value);
        return found == managedStrings.end()
            ? value
            : found->second->value.c_str();
    });
}

ZPLUS_INPUT_API const char* zpi_number_text(std::int64_t bits) noexcept {
    return guard<const char*>([bits] {
        std::lock_guard lock(inputMutex);
        return retain(zplus::runtime::formatNumber(
            std::bit_cast<double>(static_cast<std::uint64_t>(bits))));
    });
}

ZPLUS_INPUT_API const char* zpi_integer_text(std::int64_t value) noexcept {
    return guard<const char*>([value] {
        std::lock_guard lock(inputMutex);
        return retain(std::to_string(value));
    });
}

ZPLUS_INPUT_API const char* zpi_unsigned_integer_text(
    std::uint64_t value
) noexcept {
    return guard<const char*>([value] {
        std::lock_guard lock(inputMutex);
        return retain(std::to_string(value));
    });
}

ZPLUS_INPUT_API void zpi_integer_conversion_failure(
    const char* message
) noexcept {
    std::fputs(message ? message : "runtime error: invalid integer conversion\n",
               stderr);
    std::fflush(stderr);
    std::exit(EXIT_FAILURE);
}

ZPLUS_INPUT_API const char* zpi_string_concat(
    const char* left, const char* right
) noexcept {
    return guard<const char*>([left, right] {
        if (!left || !right) {
            throw std::invalid_argument("string concatenation operands must not be null");
        }
        std::string combined;
        {
            std::lock_guard lock(managedMemoryMutex);
            combined = std::string(left) + right;
        }
        return allocateManagedString(std::move(combined));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_string_compare(
    const char* left, const char* right
) noexcept {
    return guard<std::int64_t>([left, right] {
        if (!left || !right) {
            throw std::invalid_argument("string comparison operands must not be null");
        }
        std::lock_guard lock(managedMemoryMutex);
        const int result = std::string_view(left).compare(right);
        return result < 0 ? -1 : result > 0 ? 1 : 0;
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_array_create(
    const std::uintptr_t* elements, std::size_t count
) noexcept {
    return guard<std::uintptr_t>([elements, count] {
        return allocateManagedArray(elements, count);
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_array_get(
    std::uintptr_t handle, std::int64_t index
) noexcept {
    return guard<std::uintptr_t>([handle, index] {
        std::lock_guard lock(managedMemoryMutex);
        ManagedInputArray& array = checkedArrayLocked(handle);
        const auto checkedIndex = checkedArrayIndex(index, array.elements.size());
        return array.elements[static_cast<std::size_t>(checkedIndex)];
    });
}

ZPLUS_INPUT_API std::int64_t zpi_array_set(
    std::uintptr_t handle, std::int64_t index, std::uintptr_t value
) noexcept {
    return guard<std::int64_t>([handle, index, value] {
        std::lock_guard lock(managedMemoryMutex);
        ManagedInputArray& array = checkedArrayLocked(handle);
        const auto checkedIndex = checkedArrayIndex(index, array.elements.size());
        array.elements[static_cast<std::size_t>(checkedIndex)] = value;
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_array_length(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const ManagedInputArray& array = checkedArrayLocked(handle);
        if (array.elements.size() > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("array length exceeds the supported range");
        }
        return encodeNativeNumber(static_cast<double>(array.elements.size()));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_array_push(
    std::uintptr_t handle, std::uintptr_t value
) noexcept {
    return guard<std::int64_t>([handle, value] {
        std::lock_guard lock(managedMemoryMutex);
        const std::uintptr_t roots[] = {handle, value};
        TemporaryRootRange temporaryRoots(roots, 2);
        ManagedInputArray& array = checkedArrayLocked(handle);
        if (array.elements.size() == array.elements.max_size()) {
            throw std::length_error("array capacity overflow");
        }
        ensureArrayCapacity(array, array.elements.size() + 1);
        array.elements.push_back(value);
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_array_pop(std::uintptr_t handle) noexcept {
    return guard<std::uintptr_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        ManagedInputArray& array = checkedArrayLocked(handle);
        if (array.elements.empty()) {
            throw std::out_of_range("cannot pop from an empty array");
        }
        const std::uintptr_t value = array.elements.back();
        array.elements.pop_back();
        return value;
    });
}

ZPLUS_INPUT_API std::int64_t zpi_array_clear(std::uintptr_t handle) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        checkedArrayLocked(handle).elements.clear();
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_array_insert(
    std::uintptr_t handle, std::int64_t index, std::uintptr_t value
) noexcept {
    return guard<std::int64_t>([handle, index, value] {
        std::lock_guard lock(managedMemoryMutex);
        const std::uintptr_t roots[] = {handle, value};
        TemporaryRootRange temporaryRoots(roots, 2);
        ManagedInputArray& array = checkedArrayLocked(handle);
        const std::size_t insertionIndex =
            checkedArrayInsertionIndex(index, array.elements.size());
        if (array.elements.size() == array.elements.max_size()) {
            throw std::length_error("array capacity overflow");
        }
        ensureArrayCapacity(array, array.elements.size() + 1);
        array.elements.insert(
            array.elements.begin() + static_cast<std::ptrdiff_t>(insertionIndex),
            value);
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_array_remove(
    std::uintptr_t handle, std::int64_t index
) noexcept {
    return guard<std::uintptr_t>([handle, index] {
        std::lock_guard lock(managedMemoryMutex);
        ManagedInputArray& array = checkedArrayLocked(handle);
        const auto checkedIndex = checkedArrayIndex(index, array.elements.size());
        const auto element = array.elements.begin() +
            static_cast<std::ptrdiff_t>(checkedIndex);
        const std::uintptr_t value = *element;
        array.elements.erase(element);
        return value;
    });
}

ZPLUS_INPUT_API std::int64_t zpi_array_contains(
    std::uintptr_t handle, std::uintptr_t value
) noexcept {
    return guard<std::int64_t>([handle, value] {
        std::lock_guard lock(managedMemoryMutex);
        const ManagedInputArray& array = checkedArrayLocked(handle);
        return std::any_of(
            array.elements.begin(), array.elements.end(),
            [value](std::uintptr_t element) {
                return managedValuesEqualLocked(element, value);
            }) ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_sum(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const ManagedInputArray& array = checkedArrayLocked(handle);
        double total = 0.0;
        for (const std::uintptr_t element : array.elements) {
            total += std::bit_cast<double>(static_cast<std::uint64_t>(element));
        }
        return encodeNativeNumber(total);
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_average(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        if (values.empty()) {
            throw std::domain_error("average cannot be computed for an empty array");
        }
        double total = 0.0;
        for (const std::uintptr_t value : values) {
            total += std::bit_cast<double>(static_cast<std::uint64_t>(value));
        }
        return encodeNativeNumber(total / static_cast<double>(values.size()));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_min(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        if (values.empty()) {
            throw std::domain_error("min cannot be computed for an empty array");
        }
        double result = std::bit_cast<double>(static_cast<std::uint64_t>(values.front()));
        for (std::size_t index = 1; index < values.size(); ++index) {
            result = std::min(result, std::bit_cast<double>(
                static_cast<std::uint64_t>(values[index])));
        }
        return encodeNativeNumber(result);
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_max(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        if (values.empty()) {
            throw std::domain_error("max cannot be computed for an empty array");
        }
        double result = std::bit_cast<double>(static_cast<std::uint64_t>(values.front()));
        for (std::size_t index = 1; index < values.size(); ++index) {
            result = std::max(result, std::bit_cast<double>(
                static_cast<std::uint64_t>(values[index])));
        }
        return encodeNativeNumber(result);
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_reverse(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::vector<std::uintptr_t> values;
        {
            std::lock_guard lock(managedMemoryMutex);
            values = checkedArrayLocked(handle).elements;
        }
        std::reverse(values.begin(), values.end());
        return static_cast<std::int64_t>(
            allocateManagedArray(values.data(), values.size()));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_sort(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::vector<std::uintptr_t> values;
        {
            std::lock_guard lock(managedMemoryMutex);
            values = checkedArrayLocked(handle).elements;
        }
        std::stable_sort(values.begin(), values.end(), [](auto left, auto right) {
            return std::bit_cast<double>(static_cast<std::uint64_t>(left)) <
                std::bit_cast<double>(static_cast<std::uint64_t>(right));
        });
        return static_cast<std::int64_t>(
            allocateManagedArray(values.data(), values.size()));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_unique(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::vector<std::uintptr_t> values;
        {
            std::lock_guard lock(managedMemoryMutex);
            values = checkedArrayLocked(handle).elements;
        }
        std::vector<std::uintptr_t> unique;
        unique.reserve(values.size());
        for (const std::uintptr_t value : values) {
            const double number =
                std::bit_cast<double>(static_cast<std::uint64_t>(value));
            const bool exists = std::any_of(unique.begin(), unique.end(),
                [number](std::uintptr_t candidate) {
                    return std::bit_cast<double>(
                        static_cast<std::uint64_t>(candidate)) == number;
                });
            if (!exists) unique.push_back(value);
        }
        return static_cast<std::int64_t>(
            allocateManagedArray(unique.data(), unique.size()));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_contains(
    std::uintptr_t handle, std::int64_t value
) noexcept {
    return guard<std::int64_t>([handle, value] {
        const double sought =
            std::bit_cast<double>(static_cast<std::uint64_t>(value));
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        return std::any_of(values.begin(), values.end(), [sought](auto element) {
            return std::bit_cast<double>(
                static_cast<std::uint64_t>(element)) == sought;
        }) ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_count(
    std::uintptr_t handle, std::int64_t value
) noexcept {
    return guard<std::int64_t>([handle, value] {
        const double sought =
            std::bit_cast<double>(static_cast<std::uint64_t>(value));
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        const auto count = std::count_if(values.begin(), values.end(),
            [sought](auto element) {
                return std::bit_cast<double>(
                    static_cast<std::uint64_t>(element)) == sought;
            });
        return encodeNativeNumber(static_cast<double>(count));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_first(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        if (values.empty()) throw std::out_of_range(
            "first cannot be used with an empty array");
        return static_cast<std::int64_t>(values.front());
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_last(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const auto& values = checkedArrayLocked(handle).elements;
        if (values.empty()) throw std::out_of_range(
            "last cannot be used with an empty array");
        return static_cast<std::int64_t>(values.back());
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_collections_isEmpty(
    std::uintptr_t handle
) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        return checkedArrayLocked(handle).elements.empty()
            ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_raw_alloc(std::size_t size) noexcept {
    return guard<std::uintptr_t>([&] {
        if (size == 0) return std::uintptr_t{0};
        void* address = std::malloc(size);
        if (!address) return std::uintptr_t{0};
        std::lock_guard lock(rawAllocationMutex);
        try {
            rawAllocations.emplace(address, RawAllocationRecord{size});
        } catch (...) {
            std::free(address);
            throw;
        }
        return reinterpret_cast<std::uintptr_t>(address);
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_raw_aligned_alloc(
    std::size_t alignment, std::size_t size
) noexcept {
    return guard<std::uintptr_t>([&] {
        if (size == 0) return std::uintptr_t{0};
        if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
            throw std::invalid_argument(
                "aligned allocation alignment must be a positive power of two");
        }
        alignment = std::max(alignment, sizeof(void*));
        void* address = nullptr;
#if defined(_WIN32)
        address = _aligned_malloc(size, alignment);
#else
        if (posix_memalign(&address, alignment, size) != 0) address = nullptr;
#endif
        if (!address) return std::uintptr_t{0};
        std::lock_guard lock(rawAllocationMutex);
        try {
            rawAllocations.emplace(address,
                RawAllocationRecord{size, alignment, true});
        } catch (...) {
#if defined(_WIN32)
            _aligned_free(address);
#else
            std::free(address);
#endif
            throw;
        }
        return reinterpret_cast<std::uintptr_t>(address);
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_raw_realloc(
    std::uintptr_t rawAddress, std::size_t size
) noexcept {
    return guard<std::uintptr_t>([&] {
        if (rawAddress == 0) {
            if (size == 0) return std::uintptr_t{0};
            void* address = std::malloc(size);
            if (!address) return std::uintptr_t{0};
            std::lock_guard lock(rawAllocationMutex);
            try {
                rawAllocations.emplace(address, RawAllocationRecord{size});
            } catch (...) {
                std::free(address);
                throw;
            }
            return reinterpret_cast<std::uintptr_t>(address);
        }
        void* oldAddress = reinterpret_cast<void*>(rawAddress);
        std::lock_guard lock(rawAllocationMutex);
        rawAllocations.reserve(rawAllocations.size() + 1);
        const auto found = rawAllocations.find(oldAddress);
        if (found == rawAllocations.end()) {
            throw std::runtime_error("reallocation pointer is not a live Z+ allocation");
        }
        if (size == 0) {
            const RawAllocationRecord record = found->second;
#if defined(_WIN32)
            if (record.aligned) _aligned_free(oldAddress);
            else std::free(oldAddress);
#else
            std::free(oldAddress);
#endif
            rawAllocations.erase(found);
            return std::uintptr_t{0};
        }
        if (found->second.aligned) {
            void* replacement = nullptr;
#if defined(_WIN32)
            replacement = _aligned_malloc(size, found->second.alignment);
#else
            if (posix_memalign(&replacement, found->second.alignment, size) != 0) {
                replacement = nullptr;
            }
#endif
            if (!replacement) return std::uintptr_t{0};
            std::memcpy(replacement, oldAddress, std::min(size, found->second.size));
            try {
                rawAllocations.emplace(replacement,
                    RawAllocationRecord{size, found->second.alignment, true});
            } catch (...) {
#if defined(_WIN32)
                _aligned_free(replacement);
#else
                std::free(replacement);
#endif
                throw;
            }
#if defined(_WIN32)
            _aligned_free(oldAddress);
#else
            std::free(oldAddress);
#endif
            rawAllocations.erase(oldAddress);
            return reinterpret_cast<std::uintptr_t>(replacement);
        }
        void* replacement = std::realloc(oldAddress, size);
        if (!replacement) return std::uintptr_t{0};
        const std::size_t alignment = found->second.alignment;
        auto allocationNode = rawAllocations.extract(found);
        allocationNode.key() = replacement;
        allocationNode.mapped() = RawAllocationRecord{size, alignment};
        rawAllocations.insert(std::move(allocationNode));
        return reinterpret_cast<std::uintptr_t>(replacement);
    });
}

ZPLUS_INPUT_API std::int64_t zpi_raw_free(std::uintptr_t rawAddress) noexcept {
    return guard<std::int64_t>([&] {
        if (rawAddress == 0) return std::int64_t{0};
        void* address = reinterpret_cast<void*>(rawAddress);
        std::lock_guard lock(rawAllocationMutex);
        const auto found = rawAllocations.find(address);
        if (found == rawAllocations.end()) {
            throw std::runtime_error("free pointer is not a live Z+ allocation");
        }
#if defined(_WIN32)
        if (found->second.aligned) _aligned_free(address);
        else std::free(address);
#else
        std::free(address);
#endif
        rawAllocations.erase(found);
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_memory_heapUsed() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        return encodeNativeNumber(static_cast<double>(managedBytes));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_memory_heapObjects() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        const std::size_t count = managedStrings.size() + managedArrays.size() +
            managedStructs.size() + managedClosures.size();
        if (count > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("managed heap object count exceeds supported range");
        }
        return encodeNativeNumber(static_cast<double>(count));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_memory_collect() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        collectManagedStringsLocked();
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_memory_collectionCount() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        if (collectionCount > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("collection count exceeds supported range");
        }
        return encodeNativeNumber(static_cast<double>(collectionCount));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_memory_setThreshold(
    std::int64_t bytes
) noexcept {
    return guard<std::int64_t>([bytes] {
        const double decoded =
            std::bit_cast<double>(static_cast<std::uint64_t>(bytes));
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded ||
            decoded < 1024.0 ||
            decoded > static_cast<double>(maximumCollectionThreshold)) {
            throw std::invalid_argument(
                "memory threshold must be from 1024 through 1099511627776 bytes");
        }
        std::lock_guard lock(managedMemoryMutex);
        minimumCollectionThreshold = static_cast<std::size_t>(decoded);
        nextCollectionThreshold = std::max(minimumCollectionThreshold, managedBytes);
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_sqlite_open(const char* path) noexcept {
    return guard<std::int64_t>([path] {
        if (!path) throw std::invalid_argument("path must not be null");
        return zplus::sqlite::openDatabase(path);
    });
}

ZPLUS_INPUT_API std::int64_t zpi_sqlite_close(std::int64_t handle) noexcept {
    return guard<std::int64_t>([handle] {
        zplus::sqlite::closeDatabase(handle);
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_sqlite_execute(
    std::int64_t handle, const char* sql, const char* parametersJson
) noexcept {
    return guard<std::int64_t>([handle, sql, parametersJson] {
        if (!sql || !parametersJson) {
            throw std::invalid_argument("SQL and parameters must not be null");
        }
        return zplus::sqlite::execute(handle, sql, parametersJson);
    });
}

ZPLUS_INPUT_API const char* zpi_sqlite_query(
    std::int64_t handle, const char* sql, const char* parametersJson
) noexcept {
    return guard<const char*>([handle, sql, parametersJson] {
        if (!sql || !parametersJson) {
            throw std::invalid_argument("SQL and parameters must not be null");
        }
        return allocateManagedString(
            zplus::sqlite::query(handle, sql, parametersJson));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_sqlite_changes(std::int64_t handle) noexcept {
    return guard<std::int64_t>([handle] {
        return encodeNativeNumber(
            static_cast<double>(zplus::sqlite::changes(handle)));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_json_valid(const char* source) noexcept {
    return guard<std::int64_t>([source] {
        if (!source) throw std::invalid_argument("source must not be null");
        return zplus::json::valid(source) ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API const char* zpi_json_compact(const char* source) noexcept {
    return guard<const char*>([source] {
        if (!source) throw std::invalid_argument("source must not be null");
        return allocateManagedString(zplus::json::compact(source));
    });
}

ZPLUS_INPUT_API const char* zpi_json_quote(const char* value) noexcept {
    return guard<const char*>([value] {
        if (!value) throw std::invalid_argument("value must not be null");
        return allocateManagedString(zplus::json::quote(value));
    });
}

ZPLUS_INPUT_API const char* zpi_json_get(
    const char* source, const char* pointer
) noexcept {
    return guard<const char*>([source, pointer] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        return allocateManagedString(zplus::json::getRaw(source, pointer));
    });
}

ZPLUS_INPUT_API const char* zpi_json_getString(
    const char* source, const char* pointer
) noexcept {
    return guard<const char*>([source, pointer] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        return allocateManagedString(zplus::json::getString(source, pointer));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_json_getNumber(
    const char* source, const char* pointer
) noexcept {
    return guard<std::int64_t>([source, pointer] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        return encodeNativeNumber(zplus::json::getNumber(source, pointer));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_json_getBoolean(
    const char* source, const char* pointer
) noexcept {
    return guard<std::int64_t>([source, pointer] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        return zplus::json::getBoolean(source, pointer)
            ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_json_arrayLength(
    const char* source, const char* pointer
) noexcept {
    return guard<std::int64_t>([source, pointer] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        const std::size_t count = zplus::json::arrayLength(source, pointer);
        if (count > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("JSON array is too large");
        }
        return encodeNativeNumber(static_cast<double>(count));
    });
}

ZPLUS_INPUT_API const char* zpi_json_arrayGet(
    const char* source, const char* pointer, std::int64_t index
) noexcept {
    return guard<const char*>([source, pointer, index] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        const double decoded =
            std::bit_cast<double>(static_cast<std::uint64_t>(index));
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded ||
            decoded < 0.0 || decoded >= static_cast<double>(
                std::numeric_limits<std::size_t>::max())) {
            throw std::domain_error("JSON array index must be a non-negative integer");
        }
        return allocateManagedString(zplus::json::arrayGet(
            source, pointer, static_cast<std::size_t>(decoded)));
    });
}

ZPLUS_INPUT_API const char* zpi_json_kind(
    const char* source, const char* pointer
) noexcept {
    return guard<const char*>([source, pointer] {
        if (!source || !pointer) {
            throw std::invalid_argument("JSON source and pointer must not be null");
        }
        return allocateManagedString(zplus::json::valueKind(source, pointer));
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_struct_create(
    std::size_t typeId, const std::uintptr_t* fields, std::size_t count
) noexcept {
    return guard<std::uintptr_t>([typeId, fields, count] {
        return allocateManagedStruct(typeId, fields, count);
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_struct_get(
    std::uintptr_t handle, std::uintptr_t fieldIndex
) noexcept {
    return guard<std::uintptr_t>([handle, fieldIndex] {
        std::lock_guard lock(managedMemoryMutex);
        const ManagedInputStruct& structure = checkedStructLocked(handle);
        if (fieldIndex >= structure.fields.size()) {
            throw std::out_of_range("struct field index is out of bounds");
        }
        return structure.fields[fieldIndex];
    });
}

ZPLUS_INPUT_API std::int64_t zpi_struct_set(
    std::uintptr_t handle, std::uintptr_t fieldIndex, std::uintptr_t value
) noexcept {
    return guard<std::int64_t>([handle, fieldIndex, value] {
        std::lock_guard lock(managedMemoryMutex);
        const std::uintptr_t roots[] = {handle, value};
        TemporaryRootRange temporaryRoots(roots, 2);
        ManagedInputStruct& structure = checkedStructLocked(handle);
        if (fieldIndex >= structure.fields.size()) {
            throw std::out_of_range("struct field index is out of bounds");
        }
        structure.fields[fieldIndex] = value;
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_struct_is_type(
    std::uintptr_t handle, std::uintptr_t typeId
) noexcept {
    return guard<std::int64_t>([handle, typeId] {
        std::lock_guard lock(managedMemoryMutex);
        const auto* address = reinterpret_cast<ManagedInputStruct*>(handle);
        const auto found = managedStructs.find(
            const_cast<ManagedInputStruct*>(address));
        return found != managedStructs.end() && found->second->typeId == typeId
            ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_closure_create(
    std::size_t functionIndex, const std::uintptr_t* captures,
    std::size_t count
) noexcept {
    return guard<std::uintptr_t>([functionIndex, captures, count] {
        return allocateManagedClosure(functionIndex, captures, count);
    });
}

ZPLUS_INPUT_API std::int64_t zpi_is_closure(std::uintptr_t handle) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        return managedClosures.contains(
            reinterpret_cast<ManagedInputClosure*>(handle))
            ? std::int64_t{1} : std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_closure_function_index(
    std::uintptr_t handle
) noexcept {
    return guard<std::uintptr_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        return checkedClosureLocked(handle).functionIndex;
    });
}

ZPLUS_INPUT_API std::uintptr_t zpi_closure_capture(
    std::uintptr_t handle, std::size_t index
) noexcept {
    return guard<std::uintptr_t>([handle, index] {
        std::lock_guard lock(managedMemoryMutex);
        const ManagedInputClosure& closure = checkedClosureLocked(handle);
        if (index >= closure.captures.size()) {
            throw std::out_of_range("closure capture index is out of bounds");
        }
        return closure.captures[index];
    });
}

ZPLUS_INPUT_API std::int64_t zpi_invalid_function_call(
    std::uintptr_t value
) noexcept {
    return guard<std::int64_t>([value] {
        (void)value;
        throw std::runtime_error(
            "attempted to call an invalid, expired, or incompatible function value");
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API std::int64_t zpi_push_roots(
    const std::uintptr_t* slots,
    std::size_t count
) noexcept {
    return guard<std::int64_t>([slots, count] {
        if (count != 0 && !slots) {
            throw std::invalid_argument("managed input root slots must not be null");
        }
        std::lock_guard lock(managedMemoryMutex);
        managedRoots.push_back({slots, count, nullptr});
        return 0;
    });
}

ZPLUS_INPUT_API std::int64_t zpi_push_roots_masked(
    const std::uintptr_t* slots,
    const std::uint8_t* mask,
    std::size_t count
) noexcept {
    return guard<std::int64_t>([slots, mask, count] {
        if (count != 0 && (!slots || !mask)) {
            throw std::invalid_argument(
                "managed input root slots and mask must not be null");
        }
        std::lock_guard lock(managedMemoryMutex);
        managedRoots.push_back({slots, count, mask});
        return 0;
    });
}

ZPLUS_INPUT_API std::int64_t zpi_pop_roots() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        if (managedRoots.empty()) {
            throw std::logic_error("managed input root stack is unbalanced");
        }
        managedRoots.pop_back();
        return 0;
    });
}

#if defined(ZPLUS_INPUT_RUNTIME_TESTING)
ZPLUS_INPUT_API std::int64_t zpi_collect_strings() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        collectManagedStringsLocked();
        if (managedStrings.size() > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("managed input object count exceeds supported range");
        }
        return static_cast<std::int64_t>(managedStrings.size());
    });
}

ZPLUS_INPUT_API std::int64_t zpi_managed_string_count() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        if (managedStrings.size() > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("managed input object count exceeds supported range");
        }
        return static_cast<std::int64_t>(managedStrings.size());
    });
}

ZPLUS_INPUT_API std::int64_t zpi_managed_array_count() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        if (managedArrays.size() > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("managed array count exceeds supported range");
        }
        return static_cast<std::int64_t>(managedArrays.size());
    });
}

ZPLUS_INPUT_API std::int64_t zpi_managed_struct_count() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        if (managedStructs.size() > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("managed struct count exceeds supported range");
        }
        return static_cast<std::int64_t>(managedStructs.size());
    });
}

ZPLUS_INPUT_API std::int64_t zpi_managed_closure_count() noexcept {
    return guard<std::int64_t>([] {
        std::lock_guard lock(managedMemoryMutex);
        if (managedClosures.size() > static_cast<std::size_t>(
                std::numeric_limits<std::int64_t>::max())) {
            throw std::overflow_error("managed closure count exceeds supported range");
        }
        return static_cast<std::int64_t>(managedClosures.size());
    });
}
#endif

ZPLUS_INPUT_API std::int64_t zpi_memory_shutdown() noexcept {
    return guard<std::int64_t>([] {
        std::scoped_lock lock(inputMutex, managedMemoryMutex);
        managedRoots.clear();
        managedStrings.clear();
        managedArrays.clear();
        managedStructs.clear();
        managedClosures.clear();
        retainedStrings.clear();
        managedBytes = 0;
        collectionCount = 0;
        minimumCollectionThreshold = 64 * 1024;
        nextCollectionThreshold = minimumCollectionThreshold;
        return 0;
    });
}

ZPLUS_INPUT_API std::int64_t zpi_read_number() noexcept {
    return guard<std::int64_t>([] { return readNumber(nullptr); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_number_prompt(const char* prompt) noexcept {
    return guard<std::int64_t>([prompt] { return readNumber(prompt); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_typed_number() noexcept {
    return guard<std::int64_t>([] { return readTypedNumber(nullptr); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_typed_number_prompt(const char* prompt) noexcept {
    return guard<std::int64_t>([prompt] { return readTypedNumber(prompt); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_int() noexcept {
    return guard<std::int64_t>([] { return readInt(nullptr); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_int_prompt(const char* prompt) noexcept {
    return guard<std::int64_t>([prompt] { return readInt(prompt); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_integer() noexcept {
    return guard<std::int64_t>([] { return readInteger(nullptr); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_integer_prompt(const char* prompt) noexcept {
    return guard<std::int64_t>([prompt] { return readInteger(prompt); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_boolean() noexcept {
    return guard<std::int64_t>([] { return readBoolean(nullptr); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_boolean_prompt(const char* prompt) noexcept {
    return guard<std::int64_t>([prompt] { return readBoolean(prompt); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_typed_boolean() noexcept {
    return guard<std::int64_t>([] { return readTypedBoolean(nullptr); });
}

ZPLUS_INPUT_API std::int64_t zpi_read_typed_boolean_prompt(const char* prompt) noexcept {
    return guard<std::int64_t>([prompt] { return readTypedBoolean(prompt); });
}
