# Pi Engine

Pi Engine is a native **C++20** 3D game engine and editor with a **Qt6** editor UI, **multi-backend RHI** (DirectX 12, DirectX 11, Vulkan, OpenGL, Metal), **NVIDIA PhysX 5** physics, **Lua 5.4** + **Muss (Rust FFI)** scripting, visual Blueprints, **Parci** particle system, **OpenUSD** / **glTF** / **GLB** / **FBX** / **OBJ** / **Alembic** / **Unreal `.uasset`** asset import, and an embedded AI MCP server.

## Key Features
- **Rendering**: Multi-backend RHI (DX12, DX11, Vulkan, OpenGL, Metal), PBR materials, normal/roughness maps, soft directional shadows, planar reflection, emissive bloom, ACES filmic tone mapping, MSAA up to 16x, NVIDIA DLSS support.
- **Physics**: Official NVIDIA PhysX 5 integration (rigid bodies, collisions, raycasts, overlaps, joints, character controller, vehicles, cloth, ragdoll).
- **Scripting & Logic**: Visual Blueprint editor, Lua 5.4.7, Muss 0.5.0 via Rust FFI, and relative project-root script resolution.
- **Editor**: Dark `#0c0d0c` / `#1a1a1a` theme with Google Material Design Icons, parent/child hierarchy assignment with Godot-style node icons (including Sprite 3D), configurable Auto-Save recovery snapshots, camera lock-to-entity, cinematic camera path rendering, and Project Launcher.
- **Packaging & Runtime**: Standalone `PiRuntime.exe` (zero Qt6 dependency), `PiPacker.exe` (AES-256-GCM encrypted `.pak` VFS), and `PiCrashHandler.exe`.
- **Asset Pipeline**: `ufbx` FBX, custom glTF/GLB multi-material PBR loader, Google Draco, Alembic, OpenUSD, local `.obj`, `.zip` model import, and Fab / Unreal `.uasset` support.

## Requirements
- Windows x64 with Visual Studio 2022/2026 (MSVC C++20)
- CMake 3.24+ & Ninja
- Qt6 (Core, Gui, Network, Svg, Widgets)
- Rust toolchain (for `Source/MussFFI`)
- Third-party SDKs placed under `ThirdParty/` (not committed to git due to size): PhysX 5, SDL3, FreeType, zlib, libpng, Lua 5.4, OpenUSD, Draco, Alembic, ufbx, miniaudio, DLSS SDK.

## Build
```bash
cmake --preset default
cmake --build build --target PiEngineEditor PiRuntime PiPacker PiCrashHandler
```

## Notes
Pre-built binaries, third-party SDKs, and personal project files are excluded from this repository. Download the latest Windows x64 editor bundle from the [Releases](https://github.com/omrcooking/PiEngine/releases) page.
