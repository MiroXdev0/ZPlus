#include "ZGraphics.hpp"
#include "../NumericFormat.hpp"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr std::uint32_t kInvalidHandle = 0xffffffffu;
std::mutex graphicsMutex;
zplus::graphics::Application* application = nullptr;
std::uintptr_t* exceptionSlot = nullptr;
std::string exceptionMessage;
std::unordered_map<int, zplus::graphics::Event> events;
std::vector<std::unique_ptr<std::string>> retainedStrings;

zplus::graphics::Application& graphics() {
    if (!application) application = new zplus::graphics::Application();
    return *application;
}

void reportFailure(const char* message) noexcept {
    if (exceptionSlot) {
        try {
            exceptionMessage = message ? message : "unknown graphics failure";
            *exceptionSlot = reinterpret_cast<std::uintptr_t>(exceptionMessage.c_str());
            return;
        } catch (...) {
            *exceptionSlot = reinterpret_cast<std::uintptr_t>(
                "native Z+ graphics failure");
            return;
        }
    }
    std::fputs("native Z+ graphics error: ", stderr);
    std::fputs(message ? message : "unknown graphics failure", stderr);
    std::fputc('\n', stderr);
    std::exit(EXIT_FAILURE);
}

template<typename Result, typename Function>
Result guard(Function&& function) noexcept {
    try {
        std::lock_guard lock(graphicsMutex);
        return function();
    } catch (const std::exception& error) {
        reportFailure(error.what());
    } catch (...) {
        reportFailure("unknown graphics failure");
    }
    return Result{};
}

std::int64_t encodeNumber(double value) {
    return std::bit_cast<std::int64_t>(value);
}

double decodeNumber(std::int64_t bits) {
    return std::bit_cast<double>(static_cast<std::uint64_t>(bits));
}

int checkedInt(std::int64_t value, const char* name) {
    if (value >= std::numeric_limits<int>::min() &&
        value <= std::numeric_limits<int>::max()) {
        return static_cast<int>(value);
    }
    double decoded = decodeNumber(value);
    if (!std::isfinite(decoded) || std::trunc(decoded) != decoded ||
        decoded < std::numeric_limits<int>::min() ||
        decoded > std::numeric_limits<int>::max()) {
        throw std::invalid_argument(std::string(name) + " must be an integer");
    }
    return static_cast<int>(decoded);
}

const char* retainString(std::string value) {
    auto string = std::make_unique<std::string>(std::move(value));
    const char* data = string->c_str();
    retainedStrings.push_back(std::move(string));
    return data;
}

zplus::graphics::Event& currentEvent(int window) {
    const auto found = events.find(window);
    if (found == events.end()) throw std::runtime_error("no graphics event is available");
    return found->second;
}

} // namespace

extern "C" void zpg_setExceptionSlot(std::uintptr_t* slot) noexcept {
    exceptionSlot = slot;
}

extern "C" std::int64_t zpg_createWindow(const char* title, std::int64_t width, std::int64_t height) noexcept {
    return guard<std::int64_t>([&] {
        return graphics().createWindow(title ? title : "", checkedInt(width, "width"), checkedInt(height, "height"));
    });
}

extern "C" std::int64_t zpg_setPosition(std::int64_t window, std::int64_t x, std::int64_t y) noexcept {
    return guard<std::int64_t>([&] {
        graphics().setPosition(checkedInt(window, "window"), checkedInt(x, "x"), checkedInt(y, "y"));
        return 0;
    });
}

extern "C" std::int64_t zpg_resize(std::int64_t window, std::int64_t width, std::int64_t height) noexcept {
    return guard<std::int64_t>([&] {
        graphics().resize(checkedInt(window, "window"), checkedInt(width, "width"), checkedInt(height, "height"));
        return 0;
    });
}

extern "C" std::int64_t zpg_setTitle(std::int64_t window, const char* title) noexcept {
    return guard<std::int64_t>([&] {
        graphics().setTitle(checkedInt(window, "window"), title ? title : "");
        return 0;
    });
}

extern "C" std::int64_t zpg_setBackground(std::int64_t window, const char* value) noexcept {
    return guard<std::int64_t>([&] {
        graphics().setBackground(checkedInt(window, "window"), zplus::graphics::parseColor(value ? value : "#000000"));
        return 0;
    });
}

extern "C" std::int64_t zpg_show(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().show(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_hide(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().hide(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_minimize(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().minimize(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_maximize(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().maximize(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_restore(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().restore(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_focus(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().focus(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_close(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().close(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_isOpen(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return graphics().isOpen(checkedInt(window, "window")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_run(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return graphics().run(checkedInt(window, "window")); }); }

extern "C" std::int64_t zpg_drawText(std::int64_t window, const char* text, std::int64_t x, std::int64_t y, const char* value, std::int64_t size) noexcept {
    return guard<std::int64_t>([&] { graphics().drawText(checkedInt(window, "window"), text ? text : "", checkedInt(x, "x"), checkedInt(y, "y"), zplus::graphics::parseColor(value ? value : "#FFFFFF"), checkedInt(size, "size")); return 0; });
}

extern "C" std::int64_t zpg_drawImage(std::int64_t window, const char* path, std::int64_t x, std::int64_t y, std::int64_t width, std::int64_t height) noexcept {
    return guard<std::int64_t>([&] { graphics().drawImage(checkedInt(window, "window"), path ? path : "", checkedInt(x, "x"), checkedInt(y, "y"), checkedInt(width, "width"), checkedInt(height, "height")); return 0; });
}

extern "C" std::int64_t zpg_drawLine(std::int64_t window, std::int64_t x1, std::int64_t y1, std::int64_t x2, std::int64_t y2, const char* value, std::int64_t thickness) noexcept {
    return guard<std::int64_t>([&] { graphics().drawLine(checkedInt(window, "window"), checkedInt(x1, "x1"), checkedInt(y1, "y1"), checkedInt(x2, "x2"), checkedInt(y2, "y2"), zplus::graphics::parseColor(value ? value : "#FFFFFF"), checkedInt(thickness, "thickness")); return 0; });
}

extern "C" std::int64_t zpg_drawRectangle(std::int64_t window, std::int64_t x, std::int64_t y, std::int64_t width, std::int64_t height, const char* value, std::int64_t filled, std::int64_t thickness) noexcept {
    return guard<std::int64_t>([&] { graphics().drawRectangle(checkedInt(window, "window"), checkedInt(x, "x"), checkedInt(y, "y"), checkedInt(width, "width"), checkedInt(height, "height"), zplus::graphics::parseColor(value ? value : "#FFFFFF"), filled != 0, checkedInt(thickness, "thickness")); return 0; });
}

extern "C" std::int64_t zpg_drawCircle(std::int64_t window, std::int64_t x, std::int64_t y, std::int64_t radius, const char* value, std::int64_t filled, std::int64_t thickness) noexcept {
    return guard<std::int64_t>([&] { graphics().drawCircle(checkedInt(window, "window"), checkedInt(x, "x"), checkedInt(y, "y"), checkedInt(radius, "radius"), zplus::graphics::parseColor(value ? value : "#FFFFFF"), filled != 0, checkedInt(thickness, "thickness")); return 0; });
}

extern "C" std::int64_t zpg_drawEllipse(std::int64_t window, std::int64_t x, std::int64_t y, std::int64_t radiusX, std::int64_t radiusY, const char* value, std::int64_t filled, std::int64_t thickness) noexcept {
    return guard<std::int64_t>([&] { graphics().drawEllipse(checkedInt(window, "window"), checkedInt(x, "x"), checkedInt(y, "y"), checkedInt(radiusX, "radiusX"), checkedInt(radiusY, "radiusY"), zplus::graphics::parseColor(value ? value : "#FFFFFF"), filled != 0, checkedInt(thickness, "thickness")); return 0; });
}

extern "C" std::int64_t zpg_clear(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().clear(checkedInt(window, "window")); return 0; }); }

extern "C" std::int64_t zpg_pollEvent(std::int64_t window) noexcept {
    return guard<std::int64_t>([&] {
        int id = checkedInt(window, "window");
        events[id] = graphics().pollEvent(id);
        return encodeNumber(static_cast<double>(events[id].type));
    });
}

extern "C" std::int64_t zpg_waitEvent(std::int64_t window) noexcept {
    return guard<std::int64_t>([&] {
        int id = checkedInt(window, "window");
        events[id] = graphics().waitEvent(id);
        return encodeNumber(static_cast<double>(events[id].type));
    });
}

extern "C" std::int64_t zpg_update(std::int64_t window) noexcept { return guard<std::int64_t>([&] { graphics().update(checkedInt(window, "window")); return 0; }); }
extern "C" std::int64_t zpg_setTargetFPS(std::int64_t window, std::int64_t fps) noexcept { return guard<std::int64_t>([&] { graphics().setTargetFPS(checkedInt(window, "window"), checkedInt(fps, "fps")); return 0; }); }
extern "C" std::int64_t zpg_deltaTimeMs(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(graphics().deltaTimeMs(checkedInt(window, "window")))); }); }
extern "C" std::int64_t zpg_framesPerSecond(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(graphics().framesPerSecond(checkedInt(window, "window")))); }); }
extern "C" std::int64_t zpg_keyDown(std::int64_t window, std::int64_t key) noexcept { return guard<std::int64_t>([&] { return graphics().keyDown(checkedInt(window, "window"), checkedInt(key, "key")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_keyPressed(std::int64_t window, std::int64_t key) noexcept { return guard<std::int64_t>([&] { return graphics().keyPressed(checkedInt(window, "window"), checkedInt(key, "key")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_keyReleased(std::int64_t window, std::int64_t key) noexcept { return guard<std::int64_t>([&] { return graphics().keyReleased(checkedInt(window, "window"), checkedInt(key, "key")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_mouseX(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(graphics().mouseX(checkedInt(window, "window")))); }); }
extern "C" std::int64_t zpg_mouseY(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(graphics().mouseY(checkedInt(window, "window")))); }); }
extern "C" std::int64_t zpg_mouseButtonDown(std::int64_t window, std::int64_t button) noexcept { return guard<std::int64_t>([&] { return graphics().mouseButtonDown(checkedInt(window, "window"), checkedInt(button, "button")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_mouseButtonPressed(std::int64_t window, std::int64_t button) noexcept { return guard<std::int64_t>([&] { return graphics().mouseButtonPressed(checkedInt(window, "window"), checkedInt(button, "button")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_mouseButtonReleased(std::int64_t window, std::int64_t button) noexcept { return guard<std::int64_t>([&] { return graphics().mouseButtonReleased(checkedInt(window, "window"), checkedInt(button, "button")) ? 1 : 0; }); }
extern "C" std::int64_t zpg_eventX(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(currentEvent(checkedInt(window, "window")).x)); }); }
extern "C" std::int64_t zpg_eventY(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(currentEvent(checkedInt(window, "window")).y)); }); }
extern "C" std::int64_t zpg_eventKey(std::int64_t window) noexcept { return guard<std::int64_t>([&] { return encodeNumber(static_cast<double>(currentEvent(checkedInt(window, "window")).key)); }); }
extern "C" const char* zpg_eventText(std::int64_t window) noexcept {
    return guard<const char*>([&] { return retainString(currentEvent(checkedInt(window, "window")).text); });
}

extern "C" const char* zpg_numberText(std::int64_t bits) noexcept {
    return guard<const char*>([&] { return retainString(zplus::runtime::formatNumber(decodeNumber(bits))); });
}
