# ZPG (Z+ Graphics)

ZPG is the `zp.graphics` Z+ module, imported with `use zp.graphics` (default
namespace `graphics`). It provides native desktop windows and immediate
drawing functions; it is not a GUI widget framework. Handles are numeric
runtime IDs, APIs are module functions, and callbacks or object methods are
not implemented.

Implemented public calls:

- `createWindow(title: string, width: number, height: number) -> number`;
  `setTitle(window: number, title: string) -> void`,
  `setPosition(window: number, x: number, y: number) -> void`,
  `resize(window: number, width: number, height: number) -> void`.
- `show/hide/minimize/maximize/restore/focus/close(window: number) -> void`,
  `isOpen(window: number) -> boolean`, `run(window: number) -> number`.
- `background(window: number, color: string) -> void`,
  `text(window: number, value: string, x: number, y: number, color: string,
  size: number) -> void`,
  `line(window: number, x1: number, y1: number, x2: number, y2: number,
  color: string, thickness: number) -> void`,
  `rectangle(window: number, x: number, y: number, width: number,
  height: number, color: string, filled: boolean, thickness: number) -> void`,
  `circle(window: number, x: number, y: number, radius: number, color:
  string, filled: boolean, thickness: number) -> void`,
  `ellipse(window: number, x: number, y: number, radiusX: number,
  radiusY: number, color: string, filled: boolean, thickness: number) -> void`.
- `image(window: number, path: string, x: number, y: number, width: number,
  height: number) -> void` (Windows only), `clear(window: number) -> void`,
  `update(window: number) -> void`, `numberText(value: number) -> string`.
- `setTargetFPS(window: number, targetFps: number) -> void`,
  `deltaTimeMs(window: number) -> number`,
  `framesPerSecond(window: number) -> number`.
- `keyDown/keyPressed/keyReleased(window: number, key: number) -> boolean`,
  `mouseButtonDown/mouseButtonPressed/mouseButtonReleased(window: number,
  button: number) -> boolean`, `mouseX/mouseY(window: number) -> number`.
- `pollEvent(window: number) -> number` (0 means none),
  `waitEvent(window: number) -> number`,
  `eventX/eventY/eventKey(window: number) -> number`,
  `eventText(window: number) -> string`. Event codes are 1 close, 2/3 mouse
  down/up, 4 mouse move, 5 key down, 6 text input, 7 key up, 8/9 focus
  gained/lost, 10 resize, and 11 mouse wheel.
- `pointInRectangle(pointX, pointY, x, y, width, height) -> boolean`,
  `rectanglesIntersect(firstX, firstY, firstWidth, firstHeight, secondX,
  secondY, secondWidth, secondHeight) -> boolean`,
  `pointInCircle(pointX, pointY, centerX, centerY, radius) -> boolean`,
  `circlesIntersect(firstX, firstY, firstRadius, secondX, secondY,
  secondRadius) -> boolean`,
  `circleRectangleIntersect(centerX, centerY, radius, x, y, width, height)
  -> boolean`,
  `lineSegmentsIntersect(firstStartX, firstStartY, firstEndX, firstEndY,
  secondStartX, secondStartY, secondEndX, secondEndY) -> boolean`.
  Geometry arguments are all `number`.

## Headless software framebuffer API

The current `zp.graphics` module also exposes a CPU RGBA framebuffer that
does not require a window. Handles are numeric. Its exact wrappers are:

- `framebufferCreate(width: number, height: number, clearColor: string)
  -> number`
- `framebufferDestroy(framebuffer: number) -> boolean`
- `framebufferWidth(framebuffer: number) -> number`,
  `framebufferHeight(framebuffer: number) -> number`,
  `framebufferByteLength(framebuffer: number) -> number`
- `framebufferSetPixel(framebuffer: number, x: number, y: number,
  color: string) -> boolean`; returns false for out-of-bounds writes.
- `framebufferGetPixel(framebuffer: number, x: number, y: number)
  -> string`; returns `#RRGGBBAA`.
- `framebufferClear(framebuffer: number, color: string) -> void`
- `framebufferDrawLine(framebuffer: number, x1: number, y1: number, x2:
  number, y2: number, color: string, thickness: number) -> void`
- `framebufferDrawRectangle(framebuffer: number, x: number, y: number,
  width: number, height: number, color: string, filled: boolean,
  thickness: number) -> void`
- `framebufferDrawCircle(framebuffer: number, x: number, y: number,
  radius: number, color: string, filled: boolean, thickness: number) -> void`
- `framebufferDrawEllipse(framebuffer: number, x: number, y: number,
  radiusX: number, radiusY: number, color: string, filled: boolean,
  thickness: number) -> void`
- `framebufferReadByte(framebuffer: number, index: number) -> number` and
  `framebufferWriteByte(framebuffer: number, index: number, value: number)
  -> void`; bytes use row-major RGBA order and indexes are bounds checked.
- `framebufferPresent(window: number, framebuffer: number) -> void` copies
  pixels into an existing window's draw buffer; the caller must update it.

The surface owns its pixels, clips shape drawing, and supports direct
pixel/byte access with bounds checks. The interpreter supports Windows and
Linux framebuffer operations without a display; Windows x64 native programs
support the same API. The Linux native backend is not implemented. The API is
exercised by [software_framebuffer.zp](examples/software_framebuffer.zp).

Color is `#RRGGBB` or `#RRGGBBAA`; dimensions are 1–16384, text size 1–512,
and line/outline thickness 1–256. Drawing operations queue until
`update`, `show`, or `run` publishes the frame; drawing commands persist
until `clear`. Call `update` once per frame before querying state.

Windows has the Win32/GDI backend; Windows x64 native programs require
`zgraphics_runtime.dll` next to the executable (the compiler packages it).
Linux interpreter graphics requires X11 and a live display. Linux native
graphics and macOS are unsupported. `image` drawing is Windows-only; the
Linux X11 backend reports it as unsupported. Window APIs are interactive; use
a display to run them.

The lower-level `zplus::graphics::Framebuffer` C++ class also remains
available. Its C++ API and platform limits are in
[ZGraphics documentation](../../../ZPGraphics/README.md); the Z+ wrapper is
the `framebuffer*` functions listed above.
