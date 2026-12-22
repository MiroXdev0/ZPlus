#include "ZGraphics.hpp"
#include "KeyCodes.hpp"

#include <stdexcept>
#include <string>
#include <iostream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static void requireAt(bool condition, int line) {
    if (!condition) {
        throw std::runtime_error("ZGraphics core test failed at line " +
                                 std::to_string(line));
    }
}
#define require(condition) requireAt((condition), __LINE__)

#ifdef _WIN32
static COLORREF pixelAt(HWND window, int x, int y) {
    HDC dc = GetDC(window);
    require(dc != nullptr);
    const COLORREF pixel = GetPixel(dc, x, y);
    ReleaseDC(window, dc);
    require(pixel != CLR_INVALID);
    return pixel;
}

static void requireNear(int actual, int expected, int tolerance = 3) {
    if (actual < expected - tolerance || actual > expected + tolerance) {
        throw std::runtime_error("ZGraphics alpha blend expected " +
            std::to_string(expected) + ", got " + std::to_string(actual));
    }
}
#endif

int main() {
    try {
    using zplus::graphics::Color;
    using zplus::graphics::parseColor;

    require(zplus::graphics::portableKeyCode(0xff1b) == 27);
    require(zplus::graphics::portableKeyCode(0xff51) == 37);
    require(zplus::graphics::portableKeyCode(0xff52) == 38);
    require(zplus::graphics::portableKeyCode(0xff53) == 39);
    require(zplus::graphics::portableKeyCode(0xff54) == 40);
    require(zplus::graphics::portableKeyCode(0xff0d) == 13);
    require(zplus::graphics::portableKeyCode('r') == 'R');
    require(zplus::graphics::portableKeyCode('R') == 'R');
    require(zplus::graphics::portableKeyCode(32) == 32);

    const Color color = parseColor("#15aBef");
    require(color.red == 0x15);
    require(color.green == 0xab);
    require(color.blue == 0xef);
    const Color translucent = parseColor("#FF800040");
    require(translucent.red == 255 && translucent.green == 128 &&
            translucent.blue == 0 && translucent.alpha == 64);
    require(parseColor("#123456").alpha == 255);

    bool invalidColorRejected = false;
    try {
        (void)parseColor("blue");
    } catch (const std::invalid_argument&) {
        invalidColorRejected = true;
    }
    require(invalidColorRejected);

    bool invalidAlphaColorRejected = false;
    try {
        (void)parseColor("#1234567G");
    } catch (const std::invalid_argument&) {
        invalidAlphaColorRejected = true;
    }
    require(invalidAlphaColorRejected);

#ifdef _WIN32
    zplus::graphics::Application app;
    bool invalidDimensionsRejected = false;
    try {
        (void)app.createWindow("invalid", 0, 100);
    } catch (const std::invalid_argument&) {
        invalidDimensionsRejected = true;
    }
    require(invalidDimensionsRejected);

    const int window = app.createWindow("ZGraphics core state test", 320, 240);
    require(app.isOpen(window));
    app.setPosition(window, 20, 30);
    app.resize(window, 320, 240);
    app.setTargetFPS(window, 1000);
    app.update(window);
    require(app.deltaTimeMs(window) >= 0);
    require(app.framesPerSecond(window) > 0);
    require(!app.keyDown(window, 65));
    require(!app.keyPressed(window, 65));
    require(!app.keyReleased(window, 65));
    require(!app.mouseButtonDown(window, 1));
    require(!app.mouseButtonPressed(window, 1));
    require(!app.mouseButtonReleased(window, 1));

    const HWND nativeWindow = FindWindowW(
        L"ZPlusGraphicsWindow", L"ZGraphics core state test");
    require(nativeWindow != nullptr);
    RECT clientBounds{};
    require(GetClientRect(nativeWindow, &clientBounds));
    require(clientBounds.right - clientBounds.left == 320);
    require(clientBounds.bottom - clientBounds.top == 240);
    require(PostMessageW(nativeWindow, WM_KEYDOWN, 'A', 0));
    app.update(window);
    require(app.keyDown(window, 'A'));
    require(app.keyPressed(window, 'A'));
    require(PostMessageW(nativeWindow, WM_KEYUP, 'A', 0));
    app.update(window);
    require(!app.keyDown(window, 'A'));
    require(app.keyReleased(window, 'A'));

    const LPARAM mousePosition = MAKELPARAM(12, 34);
    require(PostMessageW(nativeWindow, WM_MOUSEMOVE, 0, mousePosition));
    require(PostMessageW(nativeWindow, WM_LBUTTONDOWN, MK_LBUTTON, mousePosition));
    app.update(window);
    require(app.mouseX(window) == 12);
    require(app.mouseY(window) == 34);
    require(app.mouseButtonDown(window, 1));
    require(app.mouseButtonPressed(window, 1));
    require(PostMessageW(nativeWindow, WM_LBUTTONUP, 0, mousePosition));
    app.update(window);
    require(!app.mouseButtonDown(window, 1));
    require(app.mouseButtonReleased(window, 1));

    require(PostMessageW(nativeWindow, WM_KEYDOWN, 'D', 0));
    app.update(window);
    require(app.keyDown(window, 'D'));
    require(PostMessageW(nativeWindow, WM_KILLFOCUS, 0, 0));
    app.update(window);
    require(!app.keyDown(window, 'D'));
    require(app.keyReleased(window, 'D'));
    require(app.waitEvent(window).type != zplus::graphics::Event::Type::None);

    bool invalidFpsRejected = false;
    try {
        app.setTargetFPS(window, 1001);
    } catch (const std::invalid_argument&) {
        invalidFpsRejected = true;
    }
    require(invalidFpsRejected);

    const int defaultWindow = app.createWindow("ZGraphics default background test", 120, 80);
    app.show(defaultWindow);
    const HWND defaultNativeWindow = FindWindowW(
        L"ZPlusGraphicsWindow", L"ZGraphics default background test");
    require(defaultNativeWindow != nullptr);
    require(pixelAt(defaultNativeWindow, 10, 10) == RGB(0, 0, 0));
    app.close(defaultWindow);

    app.clear(window);
    app.setBackground(window, {16, 32, 48, 255});
    app.drawRectangle(window, 10, 10, 40, 30, {220, 30, 40, 255}, true, 1);
    app.drawEllipse(window, 80, 80, 15, 8, {30, 200, 220, 255}, true, 1);
    app.show(window);
    require(pixelAt(nativeWindow, 5, 5) == RGB(16, 32, 48));
    require(pixelAt(nativeWindow, 20, 20) == RGB(220, 30, 40));
    require(pixelAt(nativeWindow, 80, 80) == RGB(30, 200, 220));

    bool invalidEllipseRejected = false;
    try {
        app.drawEllipse(window, 80, 80, 0, 8, color, true, 1);
    } catch (const std::invalid_argument&) {
        invalidEllipseRejected = true;
    }
    require(invalidEllipseRejected);

    app.clear(window);
    app.setBackground(window, {24, 48, 72, 255});
    app.drawRectangle(window, 10, 10, 40, 30, {40, 200, 80, 255}, true, 1);
    require(InvalidateRect(nativeWindow, nullptr, TRUE));
    UpdateWindow(nativeWindow);
    require(pixelAt(nativeWindow, 5, 5) == RGB(16, 32, 48));
    require(pixelAt(nativeWindow, 20, 20) == RGB(220, 30, 40));
    require(pixelAt(nativeWindow, 80, 80) == RGB(30, 200, 220));
    app.update(window);
    require(pixelAt(nativeWindow, 5, 5) == RGB(24, 48, 72));
    require(pixelAt(nativeWindow, 20, 20) == RGB(40, 200, 80));
    require(pixelAt(nativeWindow, 80, 80) == RGB(24, 48, 72));

    app.resize(window, 360, 280);
    require(GetClientRect(nativeWindow, &clientBounds));
    require(clientBounds.right - clientBounds.left == 360);
    require(clientBounds.bottom - clientBounds.top == 280);
    UpdateWindow(nativeWindow);
    app.update(window);
    require(pixelAt(nativeWindow, 5, 5) == RGB(24, 48, 72));
    require(pixelAt(nativeWindow, 20, 20) == RGB(40, 200, 80));
    app.minimize(window);
    app.update(window);
    app.restore(window);
    app.update(window);
    UpdateWindow(nativeWindow);
    require(pixelAt(nativeWindow, 5, 5) == RGB(24, 48, 72));
    require(pixelAt(nativeWindow, 20, 20) == RGB(40, 200, 80));

    app.clear(window);
    app.setBackground(window, {0, 0, 255, 255});
    app.drawRectangle(window, 10, 10, 40, 30, {255, 0, 0, 128}, true, 1);
    app.drawRectangle(window, 20, 10, 20, 30, {0, 255, 0, 128}, true, 1);
    app.update(window);
    const COLORREF firstBlend = pixelAt(nativeWindow, 15, 20);
    requireNear(GetRValue(firstBlend), 128);
    requireNear(GetGValue(firstBlend), 0);
    requireNear(GetBValue(firstBlend), 127);
    const COLORREF overlapBlend = pixelAt(nativeWindow, 25, 20);
    requireNear(GetRValue(overlapBlend), 64);
    requireNear(GetGValue(overlapBlend), 128);
    requireNear(GetBValue(overlapBlend), 63);

    app.setBackground(window, color);
    app.drawText(window, "Z+ test", 8, 8, {0, 0, 0, 255}, 16);
    app.drawLine(window, 0, 0, 20, 20, {0, 0, 0, 255}, 1);
    app.drawRectangle(window, 10, 10, 40, 30, color, true, 1);
    app.drawCircle(window, 80, 80, 15, color, false, 2);
    app.clear(window);
    app.close(window);
    require(!app.isOpen(window));
    bool closeEventObserved = false;
    for (zplus::graphics::Event event = app.pollEvent(window);
         event.type != zplus::graphics::Event::Type::None;
         event = app.pollEvent(window)) {
        closeEventObserved = closeEventObserved ||
            event.type == zplus::graphics::Event::Type::Closed;
    }
    require(closeEventObserved);
#else
    zplus::graphics::Application app;
    int window = app.createWindow("ZGraphics Linux X11 state test", 320, 240);
    require(app.isOpen(window));
    app.setPosition(window, 20, 30);
    app.resize(window, 320, 240);
    app.setTargetFPS(window, 60);
    app.setBackground(window, {24, 48, 72, 255});
    app.clear(window);
    app.drawRectangle(window, 10, 10, 40, 30,
                      {40, 200, 80, 255}, true, 1);
    app.drawEllipse(window, 80, 80, 15, 8,
                    {30, 200, 220, 255}, true, 1);
    app.drawLine(window, 0, 0, 50, 50,
                 {255, 255, 255, 255}, 2);
    app.drawText(window, "Z+ X11", 8, 8,
                 {255, 255, 255, 255}, 16);
    app.show(window);
    app.update(window);
    require(app.deltaTimeMs(window) >= 0);
    require(app.framesPerSecond(window) > 0);
    app.hide(window);
    app.show(window);
    app.resize(window, 360, 280);
    app.update(window);
    app.close(window);
    require(!app.isOpen(window));

    int repeated = app.createWindow("ZGraphics Linux repeated lifecycle", 160, 120);
    require(app.isOpen(repeated));
    app.clear(repeated);
    app.update(repeated);
    app.close(repeated);
    require(!app.isOpen(repeated));
#endif
    return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
