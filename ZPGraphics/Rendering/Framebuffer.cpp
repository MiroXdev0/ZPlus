#include "../ZGraphics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace zplus::graphics {
namespace {

constexpr std::int64_t maximumDimension = 16384;
constexpr std::uint64_t maximumPixelCount = 16ULL * 1024 * 1024;

void validateThickness(int thickness) {
    if (thickness <= 0 || thickness > 256) {
        throw std::invalid_argument(
            "shape thickness must be between 1 and 256");
    }
}

bool clipLineParameter(
    long double p,
    long double q,
    long double& first,
    long double& last
) {
    if (p == 0) return q >= 0;
    const long double ratio = q / p;
    if (p < 0) {
        if (ratio > last) return false;
        first = std::max(first, ratio);
    } else {
        if (ratio < first) return false;
        last = std::min(last, ratio);
    }
    return true;
}

} // namespace

Framebuffer::Framebuffer(int width, int height, Color clearColor)
    : width_(width), height_(height) {
    if (width <= 0 || height <= 0 || width > maximumDimension ||
        height > maximumDimension) {
        throw std::invalid_argument(
            "framebuffer dimensions must be between 1 and 16384");
    }
    const std::uint64_t pixelCount =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    if (pixelCount > maximumPixelCount ||
        pixelCount > std::numeric_limits<std::size_t>::max()) {
        throw std::length_error(
            "framebuffer exceeds the 16777216 pixel limit");
    }
    pixels_.assign(static_cast<std::size_t>(pixelCount), clearColor);
}

bool Framebuffer::setPixel(int x, int y, Color color) noexcept {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return false;
    pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
            static_cast<std::size_t>(x)] = color;
    return true;
}

Color Framebuffer::pixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
        throw std::out_of_range("framebuffer pixel is outside its bounds");
    }
    return pixels_[static_cast<std::size_t>(y) *
                       static_cast<std::size_t>(width_) +
                   static_cast<std::size_t>(x)];
}

void Framebuffer::clear(Color color) {
    std::fill(pixels_.begin(), pixels_.end(), color);
}

void Framebuffer::drawLine(
    int x1, int y1, int x2, int y2, Color color, int thickness
) {
    validateThickness(thickness);
    long double first = 0;
    long double last = 1;
    const long double dx = static_cast<long double>(x2) - x1;
    const long double dy = static_cast<long double>(y2) - y1;
    if (!clipLineParameter(-dx, x1, first, last) ||
        !clipLineParameter(dx, static_cast<long double>(width_ - 1) - x1,
                           first, last) ||
        !clipLineParameter(-dy, y1, first, last) ||
        !clipLineParameter(dy, static_cast<long double>(height_ - 1) - y1,
                           first, last)) {
        return;
    }

    std::int64_t startX = static_cast<std::int64_t>(std::llround(x1 + first * dx));
    std::int64_t startY = static_cast<std::int64_t>(std::llround(y1 + first * dy));
    const std::int64_t endX = static_cast<std::int64_t>(std::llround(x1 + last * dx));
    const std::int64_t endY = static_cast<std::int64_t>(std::llround(y1 + last * dy));
    startX = std::clamp<std::int64_t>(startX, 0, width_ - 1);
    startY = std::clamp<std::int64_t>(startY, 0, height_ - 1);
    const std::int64_t boundedEndX = std::clamp<std::int64_t>(endX, 0, width_ - 1);
    const std::int64_t boundedEndY = std::clamp<std::int64_t>(endY, 0, height_ - 1);

    const std::int64_t deltaX = std::llabs(boundedEndX - startX);
    const std::int64_t stepX = startX < boundedEndX ? 1 : -1;
    const std::int64_t deltaY = -std::llabs(boundedEndY - startY);
    const std::int64_t stepY = startY < boundedEndY ? 1 : -1;
    std::int64_t error = deltaX + deltaY;
    const std::int64_t before = (thickness - 1) / 2;
    const std::int64_t after = thickness / 2;
    for (;;) {
        for (std::int64_t brushY = -before; brushY <= after; ++brushY) {
            for (std::int64_t brushX = -before; brushX <= after; ++brushX) {
                const std::int64_t px = startX + brushX;
                const std::int64_t py = startY + brushY;
                if (px >= 0 && py >= 0 && px < width_ && py < height_) {
                    setPixel(static_cast<int>(px), static_cast<int>(py), color);
                }
            }
        }
        if (startX == boundedEndX && startY == boundedEndY) break;
        const std::int64_t doubledError = 2 * error;
        if (doubledError >= deltaY) {
            error += deltaY;
            startX += stepX;
        }
        if (doubledError <= deltaX) {
            error += deltaX;
            startY += stepY;
        }
    }
}

void Framebuffer::drawRectangle(
    int x, int y, int width, int height, Color color,
    bool filled, int thickness
) {
    if (width <= 0 || height <= 0) {
        throw std::invalid_argument("rectangle dimensions must be positive");
    }
    if (!filled) validateThickness(thickness);
    const std::int64_t left = x;
    const std::int64_t top = y;
    const std::int64_t right = left + static_cast<std::int64_t>(width) - 1;
    const std::int64_t bottom = top + static_cast<std::int64_t>(height) - 1;
    const std::int64_t clippedLeft = std::max<std::int64_t>(0, left);
    const std::int64_t clippedTop = std::max<std::int64_t>(0, top);
    const std::int64_t clippedRight = std::min<std::int64_t>(width_ - 1, right);
    const std::int64_t clippedBottom = std::min<std::int64_t>(height_ - 1, bottom);
    if (clippedLeft > clippedRight || clippedTop > clippedBottom) return;

    for (std::int64_t py = clippedTop; py <= clippedBottom; ++py) {
        for (std::int64_t px = clippedLeft; px <= clippedRight; ++px) {
            if (filled || px - left < thickness || right - px < thickness ||
                py - top < thickness || bottom - py < thickness) {
                setPixel(static_cast<int>(px), static_cast<int>(py), color);
            }
        }
    }
}

void Framebuffer::drawCircle(
    int centerX, int centerY, int radius, Color color,
    bool filled, int thickness
) {
    if (radius <= 0 || radius > 8192) {
        throw std::invalid_argument("circle radius must be between 1 and 8192");
    }
    if (!filled) validateThickness(thickness);
    const std::int64_t left = std::max<std::int64_t>(0,
        static_cast<std::int64_t>(centerX) - radius);
    const std::int64_t right = std::min<std::int64_t>(width_ - 1,
        static_cast<std::int64_t>(centerX) + radius);
    const std::int64_t top = std::max<std::int64_t>(0,
        static_cast<std::int64_t>(centerY) - radius);
    const std::int64_t bottom = std::min<std::int64_t>(height_ - 1,
        static_cast<std::int64_t>(centerY) + radius);
    if (left > right || top > bottom) return;
    const long double outerRadius = radius;
    const long double outerSquared = outerRadius * outerRadius;
    const long double innerRadius = filled
        ? 0
        : std::max(0, radius - thickness);
    const long double innerSquared = innerRadius * innerRadius;
    for (std::int64_t y = top; y <= bottom; ++y) {
        for (std::int64_t x = left; x <= right; ++x) {
            const long double dx = static_cast<long double>(x) - centerX;
            const long double dy = static_cast<long double>(y) - centerY;
            const long double distanceSquared = dx * dx + dy * dy;
            if (distanceSquared <= outerSquared &&
                (filled || distanceSquared >= innerSquared)) {
                setPixel(static_cast<int>(x), static_cast<int>(y), color);
            }
        }
    }
}

void Framebuffer::drawEllipse(
    int centerX, int centerY, int radiusX, int radiusY, Color color,
    bool filled, int thickness
) {
    if (radiusX <= 0 || radiusY <= 0 || radiusX > 8192 || radiusY > 8192) {
        throw std::invalid_argument("ellipse radii must be between 1 and 8192");
    }
    if (!filled) validateThickness(thickness);
    const std::int64_t left = std::max<std::int64_t>(0,
        static_cast<std::int64_t>(centerX) - radiusX);
    const std::int64_t right = std::min<std::int64_t>(width_ - 1,
        static_cast<std::int64_t>(centerX) + radiusX);
    const std::int64_t top = std::max<std::int64_t>(0,
        static_cast<std::int64_t>(centerY) - radiusY);
    const std::int64_t bottom = std::min<std::int64_t>(height_ - 1,
        static_cast<std::int64_t>(centerY) + radiusY);
    if (left > right || top > bottom) return;
    const int innerRadiusX = filled ? 0 : std::max(0, radiusX - thickness);
    const int innerRadiusY = filled ? 0 : std::max(0, radiusY - thickness);
    for (std::int64_t y = top; y <= bottom; ++y) {
        for (std::int64_t x = left; x <= right; ++x) {
            const long double dx = static_cast<long double>(x) - centerX;
            const long double dy = static_cast<long double>(y) - centerY;
            const long double outerX = dx / radiusX;
            const long double outerY = dy / radiusY;
            const bool insideOuter = outerX * outerX + outerY * outerY <= 1;
            bool insideInner = false;
            if (innerRadiusX > 0 && innerRadiusY > 0) {
                const long double innerX = dx / innerRadiusX;
                const long double innerY = dy / innerRadiusY;
                insideInner = innerX * innerX + innerY * innerY < 1;
            }
            if (insideOuter && (filled || !insideInner)) {
                setPixel(static_cast<int>(x), static_cast<int>(y), color);
            }
        }
    }
}

} // namespace zplus::graphics
