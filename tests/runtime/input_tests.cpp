#include "Input.hpp"

#include <bit>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <vector>

extern "C" void zpi_set_exception_slot(std::uintptr_t* slot) noexcept;
extern "C" const char* zpi_read_managed() noexcept;
extern "C" const char* zpi_string_data(const char* value) noexcept;
extern "C" std::int64_t zpi_push_roots(
    const std::uintptr_t* slots, std::size_t count) noexcept;
extern "C" std::int64_t zpi_push_roots_masked(
    const std::uintptr_t* slots, const std::uint8_t* mask,
    std::size_t count) noexcept;
extern "C" std::int64_t zpi_pop_roots() noexcept;
extern "C" std::int64_t zpi_collect_strings() noexcept;
extern "C" std::int64_t zpi_managed_string_count() noexcept;
extern "C" std::uintptr_t zpi_array_create(
    const std::uintptr_t* elements, std::size_t count) noexcept;
extern "C" std::uintptr_t zpi_array_get(
    std::uintptr_t array, std::int64_t index) noexcept;
extern "C" std::int64_t zpi_array_set(
    std::uintptr_t array, std::int64_t index, std::uintptr_t value) noexcept;
extern "C" std::int64_t zpi_array_length(std::uintptr_t array) noexcept;
extern "C" std::int64_t zpi_array_push(
    std::uintptr_t array, std::uintptr_t value) noexcept;
extern "C" std::uintptr_t zpi_array_pop(std::uintptr_t array) noexcept;
extern "C" std::int64_t zpi_array_clear(std::uintptr_t array) noexcept;
extern "C" std::int64_t zpi_array_insert(
    std::uintptr_t array, std::int64_t index, std::uintptr_t value) noexcept;
extern "C" std::uintptr_t zpi_array_remove(
    std::uintptr_t array, std::int64_t index) noexcept;
extern "C" std::int64_t zpi_array_contains(
    std::uintptr_t array, std::uintptr_t value) noexcept;
extern "C" std::int64_t zpi_managed_array_count() noexcept;
extern "C" std::uintptr_t zpi_struct_create(
    std::size_t typeId, const std::uintptr_t* fields, std::size_t count) noexcept;
extern "C" std::uintptr_t zpi_struct_get(
    std::uintptr_t structure, std::uintptr_t fieldIndex) noexcept;
extern "C" std::int64_t zpi_struct_set(
    std::uintptr_t structure, std::uintptr_t fieldIndex,
    std::uintptr_t value) noexcept;
extern "C" std::int64_t zpi_struct_is_type(
    std::uintptr_t structure, std::uintptr_t typeId) noexcept;
extern "C" std::int64_t zpi_managed_struct_count() noexcept;
extern "C" std::uintptr_t zpi_closure_create(
    std::size_t functionIndex, const std::uintptr_t* captures,
    std::size_t count) noexcept;
extern "C" std::int64_t zpi_is_closure(std::uintptr_t closure) noexcept;
extern "C" std::uintptr_t zpi_closure_function_index(
    std::uintptr_t closure) noexcept;
extern "C" std::uintptr_t zpi_closure_capture(
    std::uintptr_t closure, std::size_t index) noexcept;
extern "C" std::int64_t zpi_managed_closure_count() noexcept;
extern "C" std::int64_t zpi_memory_shutdown() noexcept;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class FlushTrackingBuffer final : public std::stringbuf {
public:
    bool flushed = false;

protected:
    int sync() override {
        flushed = true;
        return std::stringbuf::sync();
    }
};

class ReadOrderBuffer final : public std::stringbuf {
public:
    ReadOrderBuffer(const bool& promptWasFlushed, bool& readBeforeFlush)
        : std::stringbuf("Ada Lovelace\n"),
          promptWasFlushed_(promptWasFlushed),
          readBeforeFlush_(readBeforeFlush) {}

protected:
    int_type underflow() override {
        if (!attemptedRead_) {
            attemptedRead_ = true;
            readBeforeFlush_ = !promptWasFlushed_;
        }
        return std::stringbuf::underflow();
    }

private:
    const bool& promptWasFlushed_;
    bool& readBeforeFlush_;
    bool attemptedRead_ = false;
};

class FailedFlushBuffer final : public std::stringbuf {
protected:
    int sync() override { return -1; }
};

void testPromptFlushesBeforeReading() {
    FlushTrackingBuffer outputBuffer;
    std::ostream output(&outputBuffer);
    bool readBeforeFlush = false;
    ReadOrderBuffer inputBuffer(outputBuffer.flushed, readBeforeFlush);
    std::istream input(&inputBuffer);

    zplus::runtime::input::writePrompt(output, "Name: ");
    const auto line = zplus::runtime::input::readLine(input);

    require(outputBuffer.flushed, "prompt output was not flushed");
    require(!readBeforeFlush, "input was requested before the prompt flush");
    require(outputBuffer.str() == "Name: ", "prompt text changed");
    require(line && *line == "Ada Lovelace", "line input changed");
}

void testPromptWriteFailureIsReported() {
    FailedFlushBuffer buffer;
    std::ostream output(&buffer);
    try {
        zplus::runtime::input::writePrompt(output, "Prompt: ");
    } catch (const std::runtime_error& error) {
        require(std::string(error.what()) == "standard output prompt write failed",
                "prompt write reported an unexpected error");
        return;
    }
    throw std::runtime_error("failed prompt flush was not reported");
}

void testManagedReadStringsSurviveAndCollect() {
    constexpr std::size_t readCount = 5000;
    std::string inputText = "held across reassignment\n";
    for (std::size_t index = 0; index < readCount; ++index) {
        inputText += "reassigned value " + std::to_string(index) + "\n";
    }
    std::istringstream input(inputText);
    std::streambuf* const originalInput = std::cin.rdbuf(input.rdbuf());
    std::uintptr_t exception = 0;
    std::uintptr_t roots[2] = {};
    zpi_set_exception_slot(&exception);
    require(zpi_push_roots(roots, 2) == 0,
            "could not install native input test roots");

    const char* const held = zpi_read_managed();
    roots[0] = reinterpret_cast<std::uintptr_t>(held);
    require(held && std::string_view(zpi_string_data(held)) ==
                "held across reassignment",
            "first managed input string was incorrect");

    for (std::size_t index = 0; index < readCount; ++index) {
        const char* const current = zpi_read_managed();
        roots[1] = reinterpret_cast<std::uintptr_t>(current);
        require(current != nullptr, "managed input returned a null string");
        require(zpi_collect_strings() == 2,
                "managed input collector retained reassigned strings");
        const std::string expected =
            "reassigned value " + std::to_string(index);
        require(std::string_view(zpi_string_data(current)) == expected,
                "managed input string changed after collection");
        require(std::string_view(zpi_string_data(held)) ==
                    "held across reassignment",
                "a still-rooted input string was invalidated");
        require(zpi_managed_string_count() == 2,
                "managed input heap grew with reassigned strings");
    }

    require(zpi_pop_roots() == 0,
            "native input test root stack was unbalanced");
    roots[0] = reinterpret_cast<std::uintptr_t>(held);
    roots[1] = 0;
    const std::uint8_t rootMask[] = {1, 0};
    require(zpi_push_roots_masked(roots, rootMask, 2) == 0,
            "could not install masked native input roots");
    roots[1] = reinterpret_cast<std::uintptr_t>(zpi_read_managed());
    require(zpi_collect_strings() == 1,
            "masked native input roots retained an excluded string");
    require(zpi_managed_string_count() == 1,
            "masked native input collection retained an excluded string");
    require(std::string_view(zpi_string_data(held)) ==
                "held across reassignment",
            "masked native input collection reclaimed a retained string");
    require(zpi_pop_roots() == 0,
            "masked native input root stack was unbalanced");
    require(zpi_memory_shutdown() == 0,
            "native input managed heap did not shut down cleanly");
    zpi_set_exception_slot(nullptr);
    std::cin.rdbuf(originalInput);
    require(exception == 0, "managed input stress test raised an exception");
}

    void testManagedArraysAndCollection() {
        const auto number = [](double value) {
        return std::bit_cast<std::uintptr_t>(value);
        };
        const auto length = [](std::uintptr_t array) {
        return std::bit_cast<double>(zpi_array_length(array));
        };
        std::uintptr_t roots[2] = {};
        std::uintptr_t childValues[] = {number(7.0)};
        require(zpi_push_roots(roots, 2) == 0,
            "could not install native array roots");
        roots[0] = zpi_array_create(childValues, 1);
        const std::uintptr_t outerValues[] = {roots[0]};
        roots[1] = zpi_array_create(outerValues, 1);
        roots[0] = 0;

        require(length(roots[1]) == 1.0,
            "native array length returned an incorrect value");
        const auto indexZero = std::bit_cast<std::int64_t>(0.0);
        const std::uintptr_t nested = zpi_array_get(roots[1], indexZero);
        require(nested != 0 && length(nested) == 1.0,
            "nested native array reference was not preserved");
        require(std::bit_cast<double>(zpi_array_get(nested, indexZero)) == 7.0,
            "native array indexing returned an incorrect value");
        require(zpi_array_set(nested, indexZero, number(42.0)) == 0 &&
            std::bit_cast<double>(zpi_array_get(nested, indexZero)) == 42.0,
            "native array assignment did not update its element");
        const auto indexOne = std::bit_cast<std::int64_t>(1.0);
        require(zpi_array_push(nested, number(55.0)) == 0 &&
                    length(nested) == 2.0 &&
                    zpi_array_contains(nested, number(55.0)) == 1,
                "native array push or contains failed");
        require(zpi_array_insert(nested, indexOne, number(99.0)) == 0 &&
                    std::bit_cast<double>(zpi_array_get(nested, indexOne)) == 99.0,
                "native array insert failed");
        require(std::bit_cast<double>(zpi_array_remove(nested, indexOne)) == 99.0 &&
                    std::bit_cast<double>(zpi_array_pop(nested)) == 55.0,
                "native array remove or pop failed");
        require(zpi_array_clear(nested) == 0 && length(nested) == 0.0,
                "native array clear failed");

            const std::uintptr_t fields[] = {roots[1]};
            roots[0] = zpi_struct_create(77, fields, 1);
            roots[1] = 0;
            require(zpi_struct_is_type(roots[0], 77) == 1 &&
                zpi_struct_is_type(roots[0], 78) == 0,
                "native struct type identity was incorrect");
            const std::uintptr_t structureArray = zpi_struct_get(roots[0], 0);
            require(structureArray != 0 && length(structureArray) == 1.0,
                "native struct field read lost its nested array");
            require(zpi_struct_set(roots[0], 0, nested) == 0 &&
                zpi_struct_get(roots[0], 0) == nested,
                "native struct field assignment failed");

                const std::uintptr_t closureCaptures[] = {roots[0]};
                roots[0] = zpi_closure_create(42, closureCaptures, 1);
                const std::uintptr_t capturedStruct = zpi_closure_capture(roots[0], 0);
                require(zpi_is_closure(roots[0]) == 1 &&
                    zpi_closure_function_index(roots[0]) == 42 &&
                    zpi_struct_is_type(capturedStruct, 77) == 1,
                    "native closure function index or captures were incorrect");

        (void)zpi_array_create(nullptr, 0);
            (void)zpi_struct_create(88, nullptr, 0);
                (void)zpi_closure_create(99, nullptr, 0);
        require(zpi_managed_array_count() == 3,
            "native array heap did not account for allocated arrays");
        (void)zpi_collect_strings();
                require(zpi_managed_array_count() == 1 && zpi_managed_struct_count() == 1 &&
                    zpi_managed_closure_count() == 1,
                "native managed collection did not retain only reachable objects");

        require(zpi_pop_roots() == 0,
            "native array root stack was unbalanced");
        require(zpi_memory_shutdown() == 0 && zpi_managed_array_count() == 0 &&
                    zpi_managed_struct_count() == 0 &&
                    zpi_managed_closure_count() == 0,
                "native managed heap did not shut down cleanly");
    }

} // namespace

int main() {
    try {
        testPromptFlushesBeforeReading();
        testPromptWriteFailureIsReported();
        testManagedReadStringsSurviveAndCollect();
        testManagedArraysAndCollection();
        std::cout << "Terminal input helper tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
