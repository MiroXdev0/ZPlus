#include "ZGraphics.hpp"
#include "KeyCodes.hpp"

#include <stdexcept>
#include <string>
#include <iostream>
#include <limits>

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

    const auto sameColor = [](Color left, Color right) {
        return left.red == right.red && left.green == right.green &&
            left.blue == right.blue && left.alpha == right.alpha;
    };
    {
        zplus::graphics::Framebuffer framebuffer(8, 6, {1, 2, 3, 4});
        require(framebuffer.width() == 8);
        require(framebuffer.height() == 6);
        require(framebuffer.size() == 48);
        require(sameColor(framebuffer.pixel(7, 5), {1, 2, 3, 4}));
        require(framebuffer.setPixel(3, 2, {5, 6, 7, 8}));
        require(sameColor(framebuffer.pixel(3, 2), {5, 6, 7, 8}));
        require(!framebuffer.setPixel(-1, 0, {9, 9, 9, 9}));
        require(!framebuffer.setPixel(8, 5, {9, 9, 9, 9}));

        bool invalidPixelReadRejected = false;
        try {
            (void)framebuffer.pixel(8, 0);
        } catch (const std::out_of_range&) {
            invalidPixelReadRejected = true;
        }
        require(invalidPixelReadRejected);

        framebuffer.clear({10, 20, 30, 40});
        require(sameColor(framebuffer.pixel(3, 2), {10, 20, 30, 40}));
        framebuffer.drawLine(-5, 2, 12, 2, {200, 1, 2, 255});
        for (int x = 0; x < framebuffer.width(); ++x) {
            require(sameColor(framebuffer.pixel(x, 2), {200, 1, 2, 255}));
        }
        framebuffer.drawLine((std::numeric_limits<int>::min)(), 5,
                             (std::numeric_limits<int>::max)(), 5,
                             {150, 140, 130, 255});
        require(sameColor(framebuffer.pixel(7, 5), {150, 140, 130, 255}));
        framebuffer.drawRectangle(-1, -1, 3, 3, {30, 40, 50, 255});
        require(sameColor(framebuffer.pixel(0, 0), {30, 40, 50, 255}));
        require(sameColor(framebuffer.pixel(1, 1), {30, 40, 50, 255}));
        require(sameColor(framebuffer.pixel(2, 1), {10, 20, 30, 40}));
        framebuffer.drawRectangle(2, 1, 4, 4, {90, 80, 70, 255}, false, 1);
        require(sameColor(framebuffer.pixel(2, 1), {90, 80, 70, 255}));
        require(sameColor(framebuffer.pixel(4, 3), {10, 20, 30, 40}));
        framebuffer.drawCircle(5, 4, 2, {40, 50, 60, 255});
        require(sameColor(framebuffer.pixel(5, 4), {40, 50, 60, 255}));
        framebuffer.drawEllipse(1, 4, 2, 1, {70, 60, 50, 255});
        require(sameColor(framebuffer.pixel(1, 4), {70, 60, 50, 255}));
        framebuffer.drawCircle(-2, 0, 3, {80, 90, 100, 255});
        require(sameColor(framebuffer.pixel(0, 0), {80, 90, 100, 255}));

        auto rawPixels = framebuffer.pixels();
        rawPixels[0] = {11, 12, 13, 14};
        require(sameColor(framebuffer.pixel(0, 0), {11, 12, 13, 14}));
    }

    bool invalidRectangleRejected = false;
    try {
        zplus::graphics::Framebuffer framebuffer(2, 2);
        framebuffer.drawRectangle(0, 0, 0, 1, {0, 0, 0, 0});
    } catch (const std::invalid_argument&) {
        invalidRectangleRejected = true;
    }
    require(invalidRectangleRejected);

    bool invalidCircleRejected = false;
    try {
        zplus::graphics::Framebuffer framebuffer(2, 2);
        framebuffer.drawCircle(0, 0, 0, {0, 0, 0, 0});
    } catch (const std::invalid_argument&) {
        invalidCircleRejected = true;
    }
    require(invalidCircleRejected);

    bool invalidFramebufferDimensionsRejected = false;
    try {
        (void)zplus::graphics::Framebuffer(0, 10);
    } catch (const std::invalid_argument&) {
        invalidFramebufferDimensionsRejected = true;
    }
    require(invalidFramebufferDimensionsRejected);

    bool oversizedFramebufferRejected = false;
    try {
        (void)zplus::graphics::Framebuffer(16384, 16384);
    } catch (const std::length_error&) {
        oversizedFramebufferRejected = true;
    }
    require(oversizedFramebufferRejected);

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

    zplus::graphics::Framebuffer presentedFrame(4, 4, {12, 34, 56, 255});
    app.clear(window);
    app.setBackground(window, {0, 0, 0, 255});
    app.drawFramebuffer(window, presentedFrame);
    app.update(window);
    UpdateWindow(nativeWindow);
    const COLORREF presentedPixel = pixelAt(nativeWindow, 1, 1);
    if (presentedPixel != RGB(12, 34, 56)) {
        throw std::runtime_error("framebuffer present got RGB(" +
            std::to_string(GetRValue(presentedPixel)) + "," +
            std::to_string(GetGValue(presentedPixel)) + "," +
            std::to_string(GetBValue(presentedPixel)) + ")");
    }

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
#endif
    return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
