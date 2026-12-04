# Z+ Dash

A five-stage neon auto-runner built in Z+ with the repository's `zp.graphics` module. The game uses original obstacle layouts, integer-safe rendering, fixed-step cube physics, collectibles, keyboard and mouse controls, progress tracking, and menu, pause, crash, and clear screens.

## Run

From the repository root:

```powershell
bin\zp.exe check test_program\geometry_dash_in_Z+\geometry_dash.zp
bin\zp.exe run test_program\geometry_dash_in_Z+\geometry_dash.zp
```

Build a native Windows executable with:

```powershell
bin\zp.exe build test_program\geometry_dash_in_Z+\geometry_dash.zp -o test_program\geometry_dash_in_Z+\ZPlusDash.exe
```

Keep `zgraphics_runtime.dll` beside the executable when running a native build. The native target is Windows x64; `zp run` is the interpreter route on other supported platforms.

## Controls

- Space, W, Up Arrow, or left click: start, confirm, or jump.
- Hold Space during takeoff for a higher jump.
- Escape: pause or resume; from a menu, return to the title.
- R: restart a run.
- Arrow keys or 1–5: choose a level.
- Enter: launch the selected level.
- N: start the next level after a clear.
- M: return to level selection after a crash.

## Levels

| # | Level | Theme | Pace |
|---:|---|---|---|
| 1 | Stereo Pulse | Blue neon introduction | 5–7 px per physics tick |
| 2 | Neon Rush | Purple and pink | 6–8 px per physics tick |
| 3 | Cyber Circuit | Cyan circuitry | 7–9 px per physics tick |
| 4 | Voltage | Orange and red | 8–10 px per physics tick |
| 5 | Overdrive | Redline neon | 9–11 px per physics tick |

Each stage has a hand-authored mix of spikes, blocks, and a collectible coin on a fixed route. Best distance is retained while the game process is open.

## Implementation

- `geometry_dash.zp` contains screen state, input, the fixed-step simulation, collision checks, and level transitions.
- `game/levels.zh` contains names, palettes, speeds, lengths, and deterministic obstacle layouts.
- `game/scene.zh` contains the parallax environment, cube and obstacle art, effects, menus, and HUD.
- Physics advances in 16 ms steps using the graphics library's monotonic `deltaTimeMs`; jump input is buffered, gravity is applied each step, and landing clamps the cube to the ground. Simulation and rendering are separate passes.

The graphics library exposes lines, rectangles, circles, text, keyboard/mouse state, and integer millisecond timing. It does not provide polygon transforms, so the cube is assembled from layered primitives; no audio is used because the graphics module has no integrated rhythm audio system.
