# RBLM Viewer

Standalone Windows/MSVC viewer for Roblox models and places. This project is
local and read-only: it does not start Roblox Studio, execute Luau, connect to
Roblox, or modify the input file.

## What is included

- `RblmViewer.exe` — the 3D viewer
- `RblmInspect.exe` — command-line loader and scene report
- `src/` — all application source
- `third_party/` — pinned source for LZ4, Zstandard, and pugixml, with licenses
- `tests/` — binary/XML parser regressions and real-map rendering smoke test

## File support

| Format | Status |
| --- | --- |
| `.rbxm` | Binary model, supported |
| `.rbxl` | Binary place/map, supported |
| `.rbxmx` | Roblox XML model v4, supported |
| `.rbxlx` | Roblox XML place v4, supported |
| Binary uncompressed chunks | Supported |
| Binary LZ4 chunks | Supported |
| Binary Zstandard chunks | Supported |

The binary reader handles the Roblox instance tree, referents, all currently
known serialized property type IDs used by the format, shared strings,
optional CFrames, content references, security capabilities, 64-bit values,
and unknown future property types without losing the rest of the scene.

## Viewer controls

- **Open file** or `Ctrl+O` — open a local Roblox file
- Drag and drop — open a local file
- **LMB drag** — orbit
- **RMB drag** — pan
- **Mouse wheel** — zoom
- `F` / **Fit scene** — frame visible scene geometry
- `1` / **Top view** — toggle orthographic top view
- `2` / **Saved view** — use the file's saved `Camera`, when present
- `W` / **Wireframe** — toggle wireframe
- `G` / **Grid** — toggle the reference grid
- **Save image** — export the current viewport as a BMP

The interface is deliberately view-only. There are no property editors,
script consoles, publish buttons, or prompts to modify the source map.

## Screenshots

| Perspective fit | Orthographic top view |
| --- | --- |
| ![Perspective view of the test map](docs/screenshots/perspective.png) | ![Orthographic top view of the test map](docs/screenshots/top-view.png) |

| Saved camera view | Wireframe mode |
| --- | --- |
| ![Saved camera view of the test map](docs/screenshots/saved-camera.png) | ![Wireframe view of the test map](docs/screenshots/wireframe.png) |

## Important rendering limitation

Roblox `.rbxl`/`.rbxm` files usually store MeshPart and texture references as
`rbxassetid://...` URLs; they do not contain the remote mesh/texture payload
needed to reproduce those assets offline. The viewer preserves those references
and draws a correctly positioned colored proxy for unsupported mesh/CSG geometry.
BaseParts, rotated CFrames, colors, transparency, wedges, cylinders, spheres,
and the hierarchy are rendered locally. The provided `dosomthinfunny.rbxl`
contains 9,682 instances and 4,650 visible Workspace parts; it can be loaded
without Roblox Studio or network access.

## Build

The repository has a PowerShell build script that locates the installed CMake
and MSVC toolchain:

```powershell
.\build.ps1 -Test
```

Equivalent CMake commands:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
```

The executables are written to:

```text
build\Release\RblmViewer.exe
build\Release\RblmInspect.exe
build\Release\RblmTests.exe
```

`build.ps1` also copies the viewer and inspector to the project root for
convenient launching.

## Run

```powershell
.\RblmViewer.exe .\dosomthinfunny.rbxl
```

The command-line argument is optional; without it, open a file from the UI.

## Verify a file without opening the UI

```powershell
.\RblmViewer.exe --validate .\dosomthinfunny.rbxl
```

Exit code `0` means the complete file was parsed, including its `PRNT` and
`END` chunks. Exit code `2` means load failure.

For a detailed report:

```powershell
.\RblmInspect.exe .\dosomthinfunny.rbxl
```

Expected facts for the included test map:

```text
instances=9682
classes=123
property_chunks=2366
property_values=340132
zstd=2491
scene_parts=4650
warnings=0
```

## Rendering test

This exercises the real map through the actual OpenGL viewer, including saved
camera, top view, wireframe, grid, fit, orbit, pan, zoom, and BMP capture:

```powershell
.\tests\render_smoke.ps1
```

It writes captures to `build\render-test\` and fails if the viewport is blank
or if a camera control does not change the rendered image.

## Direct MSVC fallback

If CMake is unavailable, use a Visual Studio Developer Command Prompt, then
run the build script after installing the CMake component. The project links
the vendored codecs and XML parser statically, so no DLL beside the executable
is required.
