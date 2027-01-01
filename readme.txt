Pi Engine (C++20 / Qt6 / DX12 / NVIDIA PhysX 5.13 / miniaudio / Lua / Muss / OpenUSD / zlib / libpng / FreeType)
=================================================================================================================

- Active Product Scope (E1): PC diorama / vehicle / architectural visualization sandbox.
  (Skeletal mesh / animation graph / Control Rig / GAS are intentionally out of scope unless E2 is explicitly chosen.)

Platform Status (honest summary):
- Windows x64    : Primary playable target (PiEngine.exe editor + zero-Qt6 PiRuntime.exe standalone player, DX12).
- Android        : GLES3 visual preview APK export (no gameplay scripts, physics, or audio runtime yet).
- Linux / macOS  : Package / build scaffolds only (no World::Tick gameplay loop yet).

Structure:
- Source/Core/     : PiCore static library
                     - World, Logger, Scene, SceneSerializer (.piscene v18 chunked, reads frozen v1..v17)
                     - MeshGenerator (with UVs), Camera, TransformGizmo (Move/Rotate/Scale)
                     - ScriptEngine:
                         * Lua 5.4.7 (primary embedded VM with live entity/physics/audio/UI/log bindings)
                         * Muss 0.5.0 (experimental Rust FFI + CLI runner)
                     - MeshCompressor (Google Draco 1.5.9 encode/decode)
                     - ModelLoader (.obj, .gltf, .glb + KHR_draco_mesh_compression, .fbx via ufbx, .abc via Alembic, .drc)
                     - ImageIO (libpng v1.6.59 + zlib v1.3.1 + WIC + TGA)
                     - FontAtlas (FreeType 2.13.3 glyph atlas, Inter, ASCII + Turkish + UI symbols)
                     - DX12Renderer (primary shipping RHI: PBR, shadows, planar reflections, bloom, ACES, volumetric clouds, particles, grass, MSAA, optional DLSS)
                     - DX11 / Vulkan / OpenGL / Metal: secondary / partial backends (not at DX12 feature parity)
                     - PhysicsWorld (NVIDIA PhysX 5.13.0 — static/kinematic/dynamic, raycast vehicles, capsule character, PBD cloth, 8 joints, buoyancy)
                     - AudioEngine (miniaudio 0.11.26, Music/SFX/Ambient buses, LPF, Schroeder reverb)
                     - ConsoleVars (r.fxaa, r.lensflare, r.autoexposure, r.panini, r.planarMix, r.screenpercentage, r.scalability, r.bloom, r.shadows, r.clouds, r.ssao, r.vignette)
- Source/Runtime/  : PiRuntime.exe standalone Windows player (zero Qt6)
- Source/Packer/   : PiPackerLib + PiPacker.exe CLI (AES-256-GCM encrypted .pak archives)
- Source/CrashHandler/ : PiCrashHandler.exe native Win32 SEH minidump + stack trace reporter
- Source/UsdBridge/: PiOpenUsdBridge.dll (OpenUSD 25.08 import/export)
- Source/Editor/   : PiEngine.exe Qt6 editor (dark theme #0c0d0c / #1a1a1a / #3975d6)
- ThirdParty/      : PhysX 5.13, OpenUSD, zlib, libpng, freetype, draco, Imath, alembic, ufbx, lua 5.4.7, miniaudio
                     (Note: ThirdParty/JoltPhysics is legacy and no longer linked.)
- cmake/           : FindZLIB.cmake redirecting vendored subprojects to static zlibstatic

Lua API bindings:
  log(msg), log_warn(msg), log_error(msg), scene_entity_count()
  entity_get_pos(name), entity_set_pos(name, x, y, z)
  entity_get_rot(name), entity_set_rot(name, x, y, z)
  entity_set_scale(name, x, y, z), entity_set_color(name, r, g, b)
  entity_impulse(name, ix, iy, iz), play_tone(freq, ms), cvar_set/get, save_*, ui_set_*
  Lifecycle callbacks during Play mode: on_start(), on_update(dt)

Controls:
- Left Click                     : Pick entity / drag Move, Rotate, Scale gizmo handles
- Right Click                    : Context menu (Add primitives, Child Camera, Import Model)
- Right Drag / Alt+Left Drag     : Orbit / Fly look camera
- Middle Drag / Shift+Right Drag : Pan camera
- Mouse Wheel                    : Zoom camera
- W/A/S/D/Q/E                    : Move camera target (Shift = faster)
- 1 / 2 / 3                      : Move / Rotate / Scale gizmo mode
- Alt+2 / Alt+3 / Alt+4 / Alt+5  : Wireframe / Unlit / Lit / Normals view mode
- F / Home / Delete              : Focus / Reset camera / Delete entity (Edit mode)
- Ctrl+Z / Ctrl+Y                : Undo / Redo (Edit mode)
- F5 / F6 / Shift+F5             : Play-Stop / Pause / Stop simulation
- F12                            : Save viewport screenshot via libpng (.png)
