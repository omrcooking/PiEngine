Pi Engine (C++20 / Qt6 / DX12 / Jolt / miniaudio / Muss / Lua / zlib / libpng / FreeType / Asset Pipeline)
==============================================================================================================

Structure:
- Source/Core/   : PiCore static library
                   - Logger, Scene, SceneSerializer (.piscene v5, reads v1..v5)
                   - MeshGenerator (with UVs), Camera, TransformGizmo (Move/Rotate/Scale)
                   - ScriptEngine:
                       * Muss 0.5.0 (omrcooking/muss, native LLVM 19 IR compiler via muss.exe check/run)
                       * Lua 5.4.7 (embedded static VM with live entity/physics/audio/log bindings)
                   - MeshCompressor (Google Draco 1.5.9 encode/decode)
                   - ModelLoader (.obj, .gltf, .glb + KHR_draco_mesh_compression, .fbx via ufbx, .abc via Alembic, .drc)
                   - ImageIO (libpng v1.6.59 + zlib v1.3.1)
                   - FontAtlas (FreeType 2.13.3 glyph atlas, ASCII + Turkish + UI symbols)
                   - DX12Renderer (PBR, PNG textures, custom mesh cache, gizmos, FreeType HUD, PNG readback)
                   - PhysicsWorld (Jolt Physics v5.7.0)
                   - AudioEngine (miniaudio 0.11.26)
- Source/Packer/ : PiPackerLib + PiPacker.exe CLI (.pipak v2 zlib-compressed archive, reads v1)
- Source/Editor/ : PiEngine.exe Qt6 editor (CustomTitleBar, borderless UI, SF Pro Text, #3975d6 accent)
- ThirdParty/    : zlib, libpng, freetype, draco, Imath, alembic, ufbx, lua 5.4.7, muss (source ref), JoltPhysics, miniaudio
- cmake/         : FindZLIB.cmake redirecting vendored subprojects to static zlibstatic

Lua API bindings:
  log(msg), log_warn(msg), log_error(msg), scene_entity_count()
  entity_get_pos(name), entity_set_pos(name, x, y, z)
  entity_get_rot(name), entity_set_rot(name, x, y, z)
  entity_set_scale(name, x, y, z), entity_set_color(name, r, g, b)
  entity_impulse(name, ix, iy, iz), play_tone(freq, ms)
  Lifecycle callbacks during Play mode: on_start(), on_update(dt)

Controls:
- Left Click                     : Pick entity / drag Move, Rotate, Scale gizmo handles
- Right Click                    : Context menu (Add Cube/Sphere/Pyramid/Plane, Import Model)
- Right Drag / Alt+Left Drag     : Orbit camera
- Middle Drag / Shift+Right Drag : Pan camera
- Mouse Wheel                    : Zoom camera
- W/A/S/D/Q/E                    : Move camera target (Shift = faster)
- 1 / 2 / 3                      : Move / Rotate / Scale gizmo mode
- F / Home / Delete              : Focus / Reset camera / Delete entity (Edit mode)
- Ctrl+Z / Ctrl+Y                : Undo / Redo (Edit mode)
- F5 / F6 / Shift+F5             : Play-Stop / Pause / Stop simulation
- F12                            : Save DX12 viewport screenshot via libpng (.png)
