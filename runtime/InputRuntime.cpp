#include "Input.hpp"
#include "Json.hpp"
#include "NumericFormat.hpp"
#include "StandardLibrary.hpp"
#include "SQLite.hpp"
#include "Archive.hpp"
#include "Compression.hpp"
#include "DataFormats.hpp"
#include "Xml.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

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

void reportFailure(const char* message) noexcept {
    if (exceptionSlot) {
        try {
            exceptionMessage = message ? message : "unknown terminal input failure";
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

double decodeNativeNumber(std::int64_t value) {
    return std::bit_cast<double>(static_cast<std::uint64_t>(value));
}

std::int64_t checkedNativeInteger(double value, const char* name) {
    if (!std::isfinite(value) || std::trunc(value) != value ||
        value < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
        value >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        throw std::invalid_argument(std::string(name) + " must be an integer");
    }
    return static_cast<std::int64_t>(value);
}

std::vector<std::string> nativeProcessArguments() {
    std::ifstream commandLine("/proc/self/cmdline", std::ios::binary);
    if (!commandLine) return {};
    std::string bytes{
        std::istreambuf_iterator<char>(commandLine),
        std::istreambuf_iterator<char>()};
    std::vector<std::string> arguments;
    std::size_t start = 0;
    while (start < bytes.size()) {
        const std::size_t end = bytes.find('\0', start);
        const std::size_t length = (end == std::string::npos ? bytes.size() : end) - start;
        arguments.emplace_back(bytes.data() + start, length);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (!arguments.empty()) arguments.erase(arguments.begin());
    return arguments;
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

} // namespace

ZPLUS_INPUT_API void zpi_set_exception_slot(std::uintptr_t* slot) noexcept {
    exceptionSlot = slot;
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

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_pi() noexcept {
    return guard<std::int64_t>([] {
        return encodeNativeNumber(zplus::stdlib::mathConstant("pi"));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_e() noexcept {
    return guard<std::int64_t>([] {
        return encodeNativeNumber(zplus::stdlib::mathConstant("e"));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_abs(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "abs", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_round(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "round", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_floor(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "floor", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_ceil(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "ceil", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_sqrt(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "sqrt", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_sin(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "sin", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_cos(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "cos", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_tan(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "tan", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_asin(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "asin", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_acos(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "acos", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_atan(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "atan", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_log(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "log", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_log10(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "log10", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_exp(std::int64_t value) noexcept {
    return guard<std::int64_t>([value] {
        return encodeNativeNumber(zplus::stdlib::mathUnary(
            "exp", std::bit_cast<double>(static_cast<std::uint64_t>(value))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_min(std::int64_t left, std::int64_t right) noexcept {
    return guard<std::int64_t>([left, right] {
        return encodeNativeNumber(zplus::stdlib::mathBinary(
            "min", std::bit_cast<double>(static_cast<std::uint64_t>(left)),
            std::bit_cast<double>(static_cast<std::uint64_t>(right))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_max(std::int64_t left, std::int64_t right) noexcept {
    return guard<std::int64_t>([left, right] {
        return encodeNativeNumber(zplus::stdlib::mathBinary(
            "max", std::bit_cast<double>(static_cast<std::uint64_t>(left)),
            std::bit_cast<double>(static_cast<std::uint64_t>(right))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_math_pow(std::int64_t left, std::int64_t right) noexcept {
    return guard<std::int64_t>([left, right] {
        return encodeNativeNumber(zplus::stdlib::mathBinary(
            "pow", std::bit_cast<double>(static_cast<std::uint64_t>(left)),
            std::bit_cast<double>(static_cast<std::uint64_t>(right))));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_env_get(const char* name) noexcept {
    return guard<const char*>([name] { if (!name) throw std::invalid_argument("name must not be null"); return allocateManagedString(zplus::stdlib::environmentGet(name)); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_env_set(const char* name, const char* value) noexcept {
    return guard<std::int64_t>([name, value] { if (!name || !value) throw std::invalid_argument("environment arguments must not be null"); zplus::stdlib::environmentSet(name, value); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_env_exists(const char* name) noexcept {
    return guard<std::int64_t>([name] { if (!name) throw std::invalid_argument("name must not be null"); return zplus::stdlib::environmentExists(name) ? 1 : 0; });
}
ZPLUS_INPUT_API const char* zpi_stdlib_env_homeDirectory() noexcept {
    return guard<const char*>([] { return allocateManagedString(zplus::stdlib::homeDirectory()); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_env_currentDirectory() noexcept {
    return guard<const char*>([] { return allocateManagedString(zplus::stdlib::currentDirectory()); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_args_count() noexcept {
    return guard<std::int64_t>([] { return encodeNativeNumber(static_cast<double>(nativeProcessArguments().size())); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_args_get(std::int64_t index) noexcept {
    return guard<const char*>([index] {
        const double decoded = decodeNativeNumber(index);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded || decoded < 0 ||
            decoded >= static_cast<double>(std::numeric_limits<std::size_t>::max())) {
            throw std::out_of_range("command-line argument index is out of range");
        }
        const auto arguments = nativeProcessArguments();
        const auto position = static_cast<std::size_t>(decoded);
        if (position >= arguments.size()) throw std::out_of_range("command-line argument index is out of range");
        return allocateManagedString(arguments[position]);
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_args_has(const char* value) noexcept {
    return guard<std::int64_t>([value] {
        if (!value) throw std::invalid_argument("value must not be null");
        const auto arguments = nativeProcessArguments();
        return std::find(arguments.begin(), arguments.end(), value) != arguments.end() ? 1 : 0;
    });
}
ZPLUS_INPUT_API std::uintptr_t zpi_stdlib_args_all() noexcept {
    return guard<std::uintptr_t>([] {
        const auto arguments = nativeProcessArguments();
        std::vector<std::uintptr_t> handles;
        handles.reserve(arguments.size());
        for (const std::string& argument : arguments) handles.push_back(reinterpret_cast<std::uintptr_t>(allocateManagedString(argument)));
        return allocateManagedArray(handles.data(), handles.size());
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_time_now() noexcept {
    return guard<std::int64_t>([] { return encodeNativeNumber(zplus::stdlib::timeNow()); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_time_monotonic() noexcept {
    return guard<std::int64_t>([] { return encodeNativeNumber(zplus::stdlib::timeMonotonic()); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_time_elapsedSince(std::int64_t timestamp) noexcept {
    return guard<std::int64_t>([timestamp] { return encodeNativeNumber(zplus::stdlib::timeElapsedSince(decodeNativeNumber(timestamp))); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_time_format(std::int64_t timestamp, const char* format) noexcept {
    return guard<const char*>([timestamp, format] { if (!format) throw std::invalid_argument("format must not be null"); return allocateManagedString(zplus::stdlib::timeFormat(decodeNativeNumber(timestamp), format)); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_time_parse(const char* value, const char* format) noexcept {
    return guard<std::int64_t>([value, format] { if (!value || !format) throw std::invalid_argument("time arguments must not be null"); return encodeNativeNumber(zplus::stdlib::timeParse(value, format)); });
}
#define ZPI_STDLIB_TIME_PART(Name, Part) \
ZPLUS_INPUT_API std::int64_t zpi_stdlib_time_##Name(std::int64_t timestamp) noexcept { \
    return guard<std::int64_t>([timestamp] { \
        return encodeNativeNumber(zplus::stdlib::timePart(Part, decodeNativeNumber(timestamp))); \
    }); \
}
ZPI_STDLIB_TIME_PART(year, "year")
ZPI_STDLIB_TIME_PART(month, "month")
ZPI_STDLIB_TIME_PART(day, "day")
ZPI_STDLIB_TIME_PART(hour, "hour")
ZPI_STDLIB_TIME_PART(minute, "minute")
ZPI_STDLIB_TIME_PART(second, "second")
#undef ZPI_STDLIB_TIME_PART
ZPLUS_INPUT_API std::int64_t zpi_stdlib_time_sleep(std::int64_t milliseconds) noexcept {
    return guard<std::int64_t>([milliseconds] {
        const double decoded = decodeNativeNumber(milliseconds);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded || decoded < 0 ||
            decoded >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
            throw std::domain_error("sleep duration must be a non-negative integer");
        }
        zplus::stdlib::timeSleep(static_cast<std::int64_t>(decoded));
        return std::int64_t{0};
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_log_debug(const char* message) noexcept {
    return guard<std::int64_t>([message] { if (!message) throw std::invalid_argument("message must not be null"); zplus::stdlib::logWrite("debug", message); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_log_info(const char* message) noexcept {
    return guard<std::int64_t>([message] { if (!message) throw std::invalid_argument("message must not be null"); zplus::stdlib::logWrite("info", message); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_log_warning(const char* message) noexcept {
    return guard<std::int64_t>([message] { if (!message) throw std::invalid_argument("message must not be null"); zplus::stdlib::logWrite("warning", message); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_log_error(const char* message) noexcept {
    return guard<std::int64_t>([message] { if (!message) throw std::invalid_argument("message must not be null"); zplus::stdlib::logWrite("error", message); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_log_setLevel(const char* level) noexcept {
    return guard<std::int64_t>([level] { if (!level) throw std::invalid_argument("level must not be null"); zplus::stdlib::logSetLevel(level); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_log_setOutput(const char* path) noexcept {
    return guard<std::int64_t>([path] { if (!path) throw std::invalid_argument("path must not be null"); zplus::stdlib::logSetOutput(path); return std::int64_t{0}; });
}

ZPLUS_INPUT_API const char* zpi_stdlib_file_read(const char* path) noexcept {
    return guard<const char*>([path] { if (!path) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::stdlib::fileRead(path)); });
}
ZPLUS_INPUT_API std::uintptr_t zpi_stdlib_file_readLines(const char* path) noexcept {
    return guard<std::uintptr_t>([path] {
        if (!path) throw std::invalid_argument("path must not be null");
        const auto lines = zplus::stdlib::fileReadLines(path);
        std::vector<std::uintptr_t> handles;
        handles.reserve(lines.size());
        for (const std::string& line : lines) handles.push_back(reinterpret_cast<std::uintptr_t>(allocateManagedString(line)));
        return allocateManagedArray(handles.data(), handles.size());
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_write(const char* path, const char* contents) noexcept {
    return guard<std::int64_t>([path, contents] { if (!path || !contents) throw std::invalid_argument("file arguments must not be null"); zplus::stdlib::fileWrite(path, contents, false); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_append(const char* path, const char* contents) noexcept {
    return guard<std::int64_t>([path, contents] { if (!path || !contents) throw std::invalid_argument("file arguments must not be null"); zplus::stdlib::fileWrite(path, contents, true); return std::int64_t{0}; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_writeLines(const char* path, std::uintptr_t handle) noexcept {
    return guard<std::int64_t>([path, handle] {
        if (!path) throw std::invalid_argument("path must not be null");
        std::vector<std::string> lines;
        {
            std::lock_guard lock(managedMemoryMutex);
            const ManagedInputArray& array = checkedArrayLocked(handle);
            lines.reserve(array.elements.size());
            for (const std::uintptr_t item : array.elements) {
                const char* text = reinterpret_cast<const char*>(item);
                const auto found = managedStrings.find(text);
                lines.push_back(found == managedStrings.end() ? (text ? text : "") : found->second->value);
            }
        }
        zplus::stdlib::fileWriteLines(path, lines);
        return std::int64_t{0};
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_exists(const char* path) noexcept {
    return guard<std::int64_t>([path] { if (!path) throw std::invalid_argument("path must not be null"); return zplus::stdlib::fileExists(path) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_delete(const char* path) noexcept {
    return guard<std::int64_t>([path] { if (!path) throw std::invalid_argument("path must not be null"); return zplus::stdlib::fileDelete(path) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_createDirectory(const char* path) noexcept {
    return guard<std::int64_t>([path] { if (!path) throw std::invalid_argument("path must not be null"); return zplus::stdlib::fileCreateDirectory(path) ? 1 : 0; });
}
ZPLUS_INPUT_API std::uintptr_t zpi_stdlib_file_listDirectory(const char* path) noexcept {
    return guard<std::uintptr_t>([path] {
        if (!path) throw std::invalid_argument("path must not be null");
        const auto entries = zplus::stdlib::fileListDirectory(path);
        std::vector<std::uintptr_t> handles;
        handles.reserve(entries.size());
        for (const std::string& entry : entries) handles.push_back(reinterpret_cast<std::uintptr_t>(allocateManagedString(entry)));
        return allocateManagedArray(handles.data(), handles.size());
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_size(const char* path) noexcept {
    return guard<std::int64_t>([path] { if (!path) throw std::invalid_argument("path must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::fileSize(path))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_file_isDirectory(const char* path) noexcept {
    return guard<std::int64_t>([path] { if (!path) throw std::invalid_argument("path must not be null"); return zplus::stdlib::fileIsDirectory(path) ? 1 : 0; });
}

ZPLUS_INPUT_API const char* zpi_stdlib_path_normalize(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::stdlib::pathUnary("normalize", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_path_extension(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::stdlib::pathUnary("extension", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_path_filename(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::stdlib::pathUnary("filename", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_path_directory(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::stdlib::pathUnary("directory", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_path_absolute(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::stdlib::pathUnary("absolute", value)); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_path_isAbsolute(const char* value) noexcept {
    return guard<std::int64_t>([value] { if (!value) throw std::invalid_argument("path must not be null"); return zplus::stdlib::pathUnary("isAbsolute", value) == "true" ? 1 : 0; });
}
ZPLUS_INPUT_API const char* zpi_stdlib_path_join(const char* left, const char* right) noexcept {
    return guard<const char*>([left, right] { if (!left || !right) throw std::invalid_argument("path arguments must not be null"); return allocateManagedString(zplus::stdlib::pathJoin(left, right)); });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_random_integer(std::int64_t minimum, std::int64_t maximum) noexcept {
    return guard<std::int64_t>([minimum, maximum] {
        const double minValue = decodeNativeNumber(minimum);
        const double maxValue = decodeNativeNumber(maximum);
        if (!std::isfinite(minValue) || std::trunc(minValue) != minValue ||
            !std::isfinite(maxValue) || std::trunc(maxValue) != maxValue ||
            minValue < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
            minValue >= static_cast<double>(std::numeric_limits<std::int64_t>::max()) ||
            maxValue < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
            maxValue >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
            throw std::domain_error("random integer bounds must be integers");
        }
        return encodeNativeNumber(static_cast<double>(zplus::stdlib::randomInteger(
            static_cast<std::int64_t>(minValue), static_cast<std::int64_t>(maxValue))));
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_random_number(std::int64_t minimum, std::int64_t maximum) noexcept {
    return guard<std::int64_t>([minimum, maximum] {
        return encodeNativeNumber(zplus::stdlib::randomNumber(
            decodeNativeNumber(minimum), decodeNativeNumber(maximum)));
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_random_boolean() noexcept {
    return guard<std::int64_t>([] { return zplus::stdlib::randomBoolean() ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_random_choice(std::uintptr_t handle) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        const ManagedInputArray& values = checkedArrayLocked(handle);
        if (values.elements.empty()) throw std::out_of_range("choice cannot be used with an empty array");
        const auto index = static_cast<std::size_t>(zplus::stdlib::randomInteger(
            0, static_cast<std::int64_t>(values.elements.size() - 1)));
        return encodeNativeNumber(decodeNativeNumber(static_cast<std::int64_t>(values.elements[index])));
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_random_shuffle(std::uintptr_t handle) noexcept {
    return guard<std::int64_t>([handle] {
        std::lock_guard lock(managedMemoryMutex);
        ManagedInputArray& values = checkedArrayLocked(handle);
        for (std::size_t index = values.elements.size(); index > 1; --index) {
            const auto selected = static_cast<std::size_t>(zplus::stdlib::randomInteger(
                0, static_cast<std::int64_t>(index - 1)));
            std::swap(values.elements[index - 1], values.elements[selected]);
        }
        return static_cast<std::int64_t>(handle);
    });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_random_seed(std::int64_t seed) noexcept {
    return guard<std::int64_t>([seed] {
        const double decoded = decodeNativeNumber(seed);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded || decoded < 0 ||
            decoded >= static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
            throw std::domain_error("random seed must be a non-negative integer");
        }
        zplus::stdlib::randomSeed(static_cast<std::uint64_t>(decoded));
        return std::int64_t{0};
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_upper(const char* value) noexcept {
    return guard<const char*>([value] {
        if (!value) throw std::invalid_argument("value must not be null");
        return allocateManagedString(zplus::stdlib::stringUnary("upper", value));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_lower(const char* value) noexcept {
    return guard<const char*>([value] {
        if (!value) throw std::invalid_argument("value must not be null");
        return allocateManagedString(zplus::stdlib::stringUnary("lower", value));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_trim(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringUnary("trim", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_trimStart(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringUnary("trimStart", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_trimEnd(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringUnary("trimEnd", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_reverse(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringUnary("reverse", value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_hexEncode(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringHexEncode(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_hexDecode(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringHexDecode(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_base64Encode(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringBase64Encode(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_base64Decode(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringBase64Decode(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_urlEncode(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringUrlEncode(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_urlDecode(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringUrlDecode(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_jsonEscape(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringJsonEscape(value)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_jsonUnescape(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringJsonUnescape(value)); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_length(const char* value) noexcept {
    return guard<std::int64_t>([value] { if (!value) throw std::invalid_argument("value must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringLength(value))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_byteLength(const char* value) noexcept {
    return guard<std::int64_t>([value] { if (!value) throw std::invalid_argument("value must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringByteLength(value))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_isValidUtf8(const char* value) noexcept {
    return guard<std::int64_t>([value] { return value ? zplus::stdlib::stringIsValidUtf8(value) : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_isWhitespace(const char* value) noexcept {
    return guard<std::int64_t>([value] { return value && zplus::stdlib::stringIsWhitespace(value) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_isNumeric(const char* value) noexcept {
    return guard<std::int64_t>([value] { return value && zplus::stdlib::stringIsNumeric(value) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_isAlphabetic(const char* value) noexcept {
    return guard<std::int64_t>([value] { return value && zplus::stdlib::stringIsAlphabetic(value) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_isAscii(const char* value) noexcept {
    return guard<std::int64_t>([value] { return value && zplus::stdlib::stringIsAscii(value) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_equalsIgnoreCase(const char* value, const char* other) noexcept {
    return guard<std::int64_t>([value, other] { if (!value || !other) throw std::invalid_argument("string arguments must not be null"); return zplus::stdlib::stringEqualsIgnoreCase(value, other) ? 1 : 0; });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_toAscii(const char* value) noexcept {
    return guard<const char*>([value] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringToAscii(value)); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_contains(const char* value, const char* search) noexcept {
    return guard<std::int64_t>([value, search] { if (!value || !search) throw std::invalid_argument("string arguments must not be null"); return value && std::string(value).find(search) != std::string::npos ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_startsWith(const char* value, const char* prefix) noexcept {
    return guard<std::int64_t>([value, prefix] { if (!value || !prefix) throw std::invalid_argument("string arguments must not be null"); return std::string(value).starts_with(prefix) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_endsWith(const char* value, const char* suffix) noexcept {
    return guard<std::int64_t>([value, suffix] { if (!value || !suffix) throw std::invalid_argument("string arguments must not be null"); return std::string(value).ends_with(suffix) ? 1 : 0; });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_replace(const char* value, const char* search, const char* replacement) noexcept {
    return guard<const char*>([value, search, replacement] { if (!value || !search || !replacement) throw std::invalid_argument("string arguments must not be null"); return allocateManagedString(zplus::stdlib::stringReplace(value, search, replacement)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_substring(const char* value, std::int64_t offset, std::int64_t size) noexcept {
    return guard<const char*>([value, offset, size] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::substring(value, static_cast<std::int64_t>(decodeNativeNumber(offset)), static_cast<std::int64_t>(decodeNativeNumber(size)))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_indexOf(const char* value, const char* search) noexcept {
    return guard<std::int64_t>([value, search] { if (!value || !search) throw std::invalid_argument("string arguments must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringIndexOf(value, search, false))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_lastIndexOf(const char* value, const char* search) noexcept {
    return guard<std::int64_t>([value, search] { if (!value || !search) throw std::invalid_argument("string arguments must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringIndexOf(value, search, true))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_count(const char* value, const char* search) noexcept {
    return guard<std::int64_t>([value, search] { if (!value || !search) throw std::invalid_argument("string arguments must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringCount(value, search))); });
}
ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_compare(const char* value, const char* other) noexcept {
    return guard<std::int64_t>([value, other] { if (!value || !other) throw std::invalid_argument("string arguments must not be null"); return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringCompare(value, other))); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_repeat(const char* value, std::int64_t repetitions) noexcept {
    return guard<const char*>([value, repetitions] { if (!value) throw std::invalid_argument("value must not be null"); const double decoded=decodeNativeNumber(repetitions); if (!std::isfinite(decoded)||std::trunc(decoded)!=decoded) throw std::domain_error("repeat count must be an integer"); return allocateManagedString(zplus::stdlib::repeat(value, static_cast<std::int64_t>(decoded))); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_slice(const char* value, std::int64_t offset, std::int64_t finish) noexcept {
    return guard<const char*>([value, offset, finish] { if (!value) throw std::invalid_argument("value must not be null"); return allocateManagedString(zplus::stdlib::stringSlice(value, static_cast<std::int64_t>(decodeNativeNumber(offset)), static_cast<std::int64_t>(decodeNativeNumber(finish)))); });
}
ZPLUS_INPUT_API std::uintptr_t zpi_stdlib_string_split(const char* value, const char* delimiter) noexcept {
    return guard<std::uintptr_t>([value, delimiter] {
        if (!value || !delimiter) throw std::invalid_argument("string arguments must not be null");
        const auto parts = zplus::stdlib::split(value, delimiter);
        std::vector<std::uintptr_t> handles;
        handles.reserve(parts.size());
        for (const std::string& part : parts) {
            handles.push_back(reinterpret_cast<std::uintptr_t>(allocateManagedString(part)));
        }
        return allocateManagedArray(handles.data(), handles.size());
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_join(std::uintptr_t handle, const char* separator) noexcept {
    return guard<const char*>([handle, separator] {
        if (!separator) throw std::invalid_argument("separator must not be null");
        std::vector<std::string> values;
        {
            std::lock_guard lock(managedMemoryMutex);
            const ManagedInputArray& array = checkedArrayLocked(handle);
            values.reserve(array.elements.size());
            for (const std::uintptr_t element : array.elements) {
                values.emplace_back(reinterpret_cast<const char*>(element));
            }
        }
        return allocateManagedString(zplus::stdlib::stringJoin(values, separator));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_padStart(const char* value, std::int64_t targetLength, const char* padding) noexcept {
    return guard<const char*>([value, targetLength, padding] {
        if (!value || !padding) throw std::invalid_argument("string arguments must not be null");
        const double decoded = decodeNativeNumber(targetLength);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded) throw std::domain_error("padding length must be an integer");
        return allocateManagedString(zplus::stdlib::stringPad(value, static_cast<std::int64_t>(decoded), padding, true));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_padEnd(const char* value, std::int64_t targetLength, const char* padding) noexcept {
    return guard<const char*>([value, targetLength, padding] {
        if (!value || !padding) throw std::invalid_argument("string arguments must not be null");
        const double decoded = decodeNativeNumber(targetLength);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded) throw std::domain_error("padding length must be an integer");
        return allocateManagedString(zplus::stdlib::stringPad(value, static_cast<std::int64_t>(decoded), padding, false));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_insert(const char* value, std::int64_t codePointIndex, const char* insertion) noexcept {
    return guard<const char*>([value, codePointIndex, insertion] {
        if (!value || !insertion) throw std::invalid_argument("string arguments must not be null");
        const double decoded = decodeNativeNumber(codePointIndex);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded) throw std::domain_error("code-point index must be an integer");
        return allocateManagedString(zplus::stdlib::stringInsert(value, static_cast<std::int64_t>(decoded), insertion));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_remove(const char* value, std::int64_t codePointIndex, std::int64_t count) noexcept {
    return guard<const char*>([value, codePointIndex, count] {
        if (!value) throw std::invalid_argument("value must not be null");
        const double index = decodeNativeNumber(codePointIndex);
        const double amount = decodeNativeNumber(count);
        if (!std::isfinite(index) || std::trunc(index) != index || !std::isfinite(amount) || std::trunc(amount) != amount) throw std::domain_error("remove arguments must be integers");
        return allocateManagedString(zplus::stdlib::stringRemove(value, static_cast<std::int64_t>(index), static_cast<std::int64_t>(amount)));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_byteOffsetOf(const char* value, std::int64_t codePointIndex) noexcept {
    return guard<std::int64_t>([value, codePointIndex] {
        if (!value) throw std::invalid_argument("value must not be null");
        const double decoded = decodeNativeNumber(codePointIndex);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded) throw std::domain_error("code-point index must be an integer");
        return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringByteOffsetOf(value, static_cast<std::int64_t>(decoded))));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_codePointAt(const char* value, std::int64_t codePointIndex) noexcept {
    return guard<std::int64_t>([value, codePointIndex] {
        if (!value) throw std::invalid_argument("value must not be null");
        const double decoded = decodeNativeNumber(codePointIndex);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded) throw std::domain_error("code-point index must be an integer");
        return encodeNativeNumber(static_cast<double>(zplus::stdlib::stringCodePointAt(value, static_cast<std::int64_t>(decoded))));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_fromCodePoint(std::int64_t codePoint) noexcept {
    return guard<const char*>([codePoint] {
        const double decoded = decodeNativeNumber(codePoint);
        if (!std::isfinite(decoded) || std::trunc(decoded) != decoded) throw std::domain_error("code point must be an integer");
        return allocateManagedString(zplus::stdlib::stringFromCodePoint(static_cast<std::int64_t>(decoded)));
    });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_normalize(const char* value, const char* form) noexcept {
    return guard<const char*>([value, form] {
        if (!value || !form) throw std::invalid_argument("string arguments must not be null");
        return allocateManagedString(zplus::stdlib::stringNormalize(value, form));
    });
}

ZPLUS_INPUT_API std::int64_t zpi_stdlib_string_regexMatches(const char* value, const char* pattern) noexcept {
    return guard<std::int64_t>([value, pattern] { if (!value || !pattern) throw std::invalid_argument("string arguments must not be null"); return zplus::stdlib::stringRegexMatches(value, pattern) ? 1 : 0; });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_regexFind(const char* value, const char* pattern) noexcept {
    return guard<const char*>([value, pattern] { if (!value || !pattern) throw std::invalid_argument("string arguments must not be null"); return allocateManagedString(zplus::stdlib::stringRegexFind(value, pattern)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_regexGroup(const char* value, const char* pattern, std::int64_t groupIndex) noexcept {
    return guard<const char*>([value, pattern, groupIndex] { if (!value || !pattern) throw std::invalid_argument("string arguments must not be null"); const double decoded=decodeNativeNumber(groupIndex); if (!std::isfinite(decoded)||std::trunc(decoded)!=decoded) throw std::domain_error("regex group index must be an integer"); return allocateManagedString(zplus::stdlib::stringRegexGroup(value, pattern, static_cast<std::int64_t>(decoded))); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_regexReplace(const char* value, const char* pattern, const char* replacement) noexcept {
    return guard<const char*>([value, pattern, replacement] { if (!value || !pattern || !replacement) throw std::invalid_argument("string arguments must not be null"); return allocateManagedString(zplus::stdlib::stringRegexReplace(value, pattern, replacement, true)); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_regexReplaceFirst(const char* value, const char* pattern, const char* replacement) noexcept {
    return guard<const char*>([value, pattern, replacement] { if (!value || !pattern || !replacement) throw std::invalid_argument("string arguments must not be null"); return allocateManagedString(zplus::stdlib::stringRegexReplace(value, pattern, replacement, false)); });
}

ZPLUS_INPUT_API const char* zpi_stdlib_string_formatNumber(std::int64_t value, std::int64_t precision) noexcept {
    return guard<const char*>([value, precision] { double decoded=decodeNativeNumber(value); double precisionDecoded=decodeNativeNumber(precision); return allocateManagedString(zplus::stdlib::stringFormatNumber(decoded, static_cast<std::int64_t>(precisionDecoded))); });
}
ZPLUS_INPUT_API const char* zpi_stdlib_string_formatInteger(std::int64_t value, std::int64_t base) noexcept {
    return guard<const char*>([value, base] { double decoded=decodeNativeNumber(value); double baseDecoded=decodeNativeNumber(base); const auto integer=static_cast<std::int64_t>(decoded); return allocateManagedString(zplus::stdlib::stringFormatInteger(integer, static_cast<std::int64_t>(baseDecoded))); });
}

ZPLUS_INPUT_API const char* zpi_data_csv_parse(const char* source, const char* delimiter) noexcept {
    return guard<const char*>([source, delimiter] {
        if (!source || !delimiter) throw std::invalid_argument("CSV arguments must not be null");
        const std::string separator(delimiter);
        if (separator.size() != 1) throw std::invalid_argument("CSV delimiter must be one byte");
        return allocateManagedString(zplus::data::csvParse(source, separator[0]));
    });
}
ZPLUS_INPUT_API const char* zpi_data_csv_serialize(const char* rows, const char* delimiter) noexcept {
    return guard<const char*>([rows, delimiter] {
        if (!rows || !delimiter) throw std::invalid_argument("CSV arguments must not be null");
        const std::string separator(delimiter);
        if (separator.size() != 1) throw std::invalid_argument("CSV delimiter must be one byte");
        return allocateManagedString(zplus::data::csvSerialize(rows, separator[0]));
    });
}
ZPLUS_INPUT_API const char* zpi_data_csv_parseWithHeaders(const char* source, const char* delimiter) noexcept {
    return guard<const char*>([source, delimiter] {
        if (!source || !delimiter) throw std::invalid_argument("CSV arguments must not be null");
        const std::string separator(delimiter);
        if (separator.size() != 1) throw std::invalid_argument("CSV delimiter must be one byte");
        return allocateManagedString(zplus::data::csvParseWithHeaders(source, separator[0]));
    });
}
ZPLUS_INPUT_API const char* zpi_data_csv_field(const char* record, const char* name) noexcept {
    return guard<const char*>([record, name] { if (!record || !name) throw std::invalid_argument("CSV arguments must not be null"); return allocateManagedString(zplus::data::csvField(record, name)); });
}

ZPLUS_INPUT_API std::int64_t zpi_data_binary_length(const char* hex) noexcept {
    return guard<std::int64_t>([hex] { if (!hex) throw std::invalid_argument("hex must not be null"); return encodeNativeNumber(static_cast<double>(zplus::data::binaryLength(hex))); });
}
ZPLUS_INPUT_API std::int64_t zpi_data_binary_readInteger(const char* hex, std::int64_t offset, std::int64_t width, std::int64_t littleEndian, std::int64_t signedValue) noexcept {
    return guard<std::int64_t>([=] {
        if (!hex) throw std::invalid_argument("hex must not be null");
        return encodeNativeNumber(static_cast<double>(zplus::data::binaryReadInteger(
            hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"),
            checkedNativeInteger(decodeNativeNumber(width), "binary width"),
            decodeNativeNumber(littleEndian) != 0.0, decodeNativeNumber(signedValue) != 0.0)));
    });
}
ZPLUS_INPUT_API const char* zpi_data_binary_writeInteger(const char* hex, std::int64_t offset, std::int64_t width, std::int64_t value, std::int64_t littleEndian) noexcept {
    return guard<const char*>([=] {
        if (!hex) throw std::invalid_argument("hex must not be null");
        return allocateManagedString(zplus::data::binaryWriteInteger(
            hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"),
            checkedNativeInteger(decodeNativeNumber(width), "binary width"),
            checkedNativeInteger(decodeNativeNumber(value), "binary integer"),
            decodeNativeNumber(littleEndian) != 0.0));
    });
}
ZPLUS_INPUT_API const char* zpi_data_binary_slice(const char* hex, std::int64_t offset, std::int64_t length) noexcept {
    return guard<const char*>([=] { if (!hex) throw std::invalid_argument("hex must not be null"); return allocateManagedString(zplus::data::binarySlice(hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"), checkedNativeInteger(decodeNativeNumber(length), "binary length"))); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_append(const char* left, const char* right) noexcept {
    return guard<const char*>([left, right] { if (!left || !right) throw std::invalid_argument("binary arguments must not be null"); return allocateManagedString(zplus::data::binaryAppend(left, right)); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_insert(const char* hex, std::int64_t offset, const char* inserted) noexcept {
    return guard<const char*>([=] { if (!hex || !inserted) throw std::invalid_argument("binary arguments must not be null"); return allocateManagedString(zplus::data::binaryInsert(hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"), inserted)); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_remove(const char* hex, std::int64_t offset, std::int64_t length) noexcept {
    return guard<const char*>([=] { if (!hex) throw std::invalid_argument("hex must not be null"); return allocateManagedString(zplus::data::binaryRemove(hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"), checkedNativeInteger(decodeNativeNumber(length), "binary length"))); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_copy(const char* hex) noexcept {
    return guard<const char*>([hex] { if (!hex) throw std::invalid_argument("hex must not be null"); return allocateManagedString(zplus::data::binaryCopy(hex)); });
}
ZPLUS_INPUT_API std::int64_t zpi_data_binary_compare(const char* left, const char* right) noexcept {
    return guard<std::int64_t>([left, right] { if (!left || !right) throw std::invalid_argument("binary arguments must not be null"); return encodeNativeNumber(static_cast<double>(zplus::data::binaryCompare(left, right))); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_toHex(const char* hex) noexcept {
    return guard<const char*>([hex] { if (!hex) throw std::invalid_argument("hex must not be null"); return allocateManagedString(zplus::data::binaryToHex(hex)); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_fromHex(const char* text) noexcept {
    return guard<const char*>([text] { if (!text) throw std::invalid_argument("text must not be null"); return allocateManagedString(zplus::data::binaryFromHex(text)); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_toBase64(const char* hex) noexcept {
    return guard<const char*>([hex] { if (!hex) throw std::invalid_argument("hex must not be null"); return allocateManagedString(zplus::data::binaryToBase64(hex)); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_fromBase64(const char* text) noexcept {
    return guard<const char*>([text] { if (!text) throw std::invalid_argument("text must not be null"); return allocateManagedString(zplus::data::binaryFromBase64(text)); });
}
ZPLUS_INPUT_API std::int64_t zpi_data_binary_readFloat(const char* hex, std::int64_t offset, std::int64_t width, std::int64_t littleEndian) noexcept {
    return guard<std::int64_t>([=] { if (!hex) throw std::invalid_argument("hex must not be null"); return encodeNativeNumber(zplus::data::binaryReadFloat(hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"), checkedNativeInteger(decodeNativeNumber(width), "binary width"), decodeNativeNumber(littleEndian) != 0.0)); });
}
ZPLUS_INPUT_API const char* zpi_data_binary_writeFloat(const char* hex, std::int64_t offset, std::int64_t width, std::int64_t value, std::int64_t littleEndian) noexcept {
    return guard<const char*>([=] { if (!hex) throw std::invalid_argument("hex must not be null"); return allocateManagedString(zplus::data::binaryWriteFloat(hex, checkedNativeInteger(decodeNativeNumber(offset), "binary offset"), checkedNativeInteger(decodeNativeNumber(width), "binary width"), decodeNativeNumber(value), decodeNativeNumber(littleEndian) != 0.0)); });
}

ZPLUS_INPUT_API std::int64_t zpi_data_xml_valid(const char* source) noexcept {
    return guard<std::int64_t>([source] { if (!source) throw std::invalid_argument("source must not be null"); return zplus::xml::valid(source) ? 1 : 0; });
}
ZPLUS_INPUT_API const char* zpi_data_xml_rootName(const char* source) noexcept {
    return guard<const char*>([source] { if (!source) throw std::invalid_argument("source must not be null"); return allocateManagedString(zplus::xml::rootName(source)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_children(const char* source, const char* path) noexcept {
    return guard<const char*>([source, path] { if (!source || !path) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::children(source, path)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_findAll(const char* source, const char* name) noexcept {
    return guard<const char*>([source, name] { if (!source || !name) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::findAll(source, name)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_text(const char* source, const char* path) noexcept {
    return guard<const char*>([source, path] { if (!source || !path) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::text(source, path)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_attribute(const char* source, const char* path, const char* name) noexcept {
    return guard<const char*>([source, path, name] { if (!source || !path || !name) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::attribute(source, path, name)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_create(const char* root) noexcept {
    return guard<const char*>([root] { if (!root) throw std::invalid_argument("root must not be null"); return allocateManagedString(zplus::xml::create(root)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_setAttribute(const char* source, const char* path, const char* name, const char* value) noexcept {
    return guard<const char*>([source, path, name, value] { if (!source || !path || !name || !value) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::setAttribute(source, path, name, value)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_appendElement(const char* source, const char* parent, const char* name, const char* value) noexcept {
    return guard<const char*>([source, parent, name, value] { if (!source || !parent || !name || !value) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::appendElement(source, parent, name, value)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_removeAttribute(const char* source, const char* path, const char* name) noexcept {
    return guard<const char*>([source, path, name] { if (!source || !path || !name) throw std::invalid_argument("XML arguments must not be null"); return allocateManagedString(zplus::xml::removeAttribute(source, path, name)); });
}
ZPLUS_INPUT_API const char* zpi_data_xml_serialize(const char* source) noexcept {
    return guard<const char*>([source] { if (!source) throw std::invalid_argument("source must not be null"); return allocateManagedString(zplus::xml::serialize(source)); });
}

ZPLUS_INPUT_API const char* zpi_data_compression_compress(const char* hex, const char* format, std::int64_t level) noexcept {
    return guard<const char*>([hex, format, level] { if (!hex || !format) throw std::invalid_argument("compression arguments must not be null"); return allocateManagedString(zplus::compression::compressHex(hex, format, checkedNativeInteger(decodeNativeNumber(level), "compression level"))); });
}
ZPLUS_INPUT_API const char* zpi_data_compression_decompress(const char* hex, const char* format, std::int64_t limit) noexcept {
    return guard<const char*>([hex, format, limit] { if (!hex || !format) throw std::invalid_argument("compression arguments must not be null"); return allocateManagedString(zplus::compression::decompressHex(hex, format, checkedNativeInteger(decodeNativeNumber(limit), "decompression limit"))); });
}
ZPLUS_INPUT_API const char* zpi_data_archive_list(const char* path) noexcept {
    return guard<const char*>([path] { if (!path) throw std::invalid_argument("path must not be null"); return allocateManagedString(zplus::archive::list(path)); });
}
ZPLUS_INPUT_API const char* zpi_data_archive_read(const char* path, const char* name, std::int64_t limit) noexcept {
    return guard<const char*>([path, name, limit] { if (!path || !name) throw std::invalid_argument("archive arguments must not be null"); return allocateManagedString(zplus::archive::read(path, name, checkedNativeInteger(decodeNativeNumber(limit), "archive entry limit"))); });
}
ZPLUS_INPUT_API std::int64_t zpi_data_archive_add(const char* path, const char* name, const char* hex, std::int64_t overwrite) noexcept {
    return guard<std::int64_t>([path, name, hex, overwrite] { if (!path || !name || !hex) throw std::invalid_argument("archive arguments must not be null"); zplus::archive::add(path, name, hex, overwrite != 0); return std::int64_t{1}; });
}
ZPLUS_INPUT_API std::int64_t zpi_data_archive_remove(const char* path, const char* name) noexcept {
    return guard<std::int64_t>([path, name] { if (!path || !name) throw std::invalid_argument("archive arguments must not be null"); return zplus::archive::remove(path, name) ? 1 : 0; });
}
ZPLUS_INPUT_API std::int64_t zpi_data_archive_extract(const char* path, const char* destination, const char* name, std::int64_t overwrite, std::int64_t limit) noexcept {
    return guard<std::int64_t>([path, destination, name, overwrite, limit] { if (!path || !destination || !name) throw std::invalid_argument("archive arguments must not be null"); zplus::archive::extract(path, destination, name, overwrite != 0, checkedNativeInteger(decodeNativeNumber(limit), "archive entry limit")); return std::int64_t{1}; });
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
