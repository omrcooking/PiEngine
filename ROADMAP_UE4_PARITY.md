# Pi Engine — UE4 Özellik Paritesi & Yol Haritası (`ROADMAP_UE4_PARITY.md`)

Bu doküman, kullanıcının paylaştığı **9 kategorilik UE4 özellik listesini** Pi Engine'in **gerçek, doğrulanmış** mevcut durumu ile dürüstçe eşleştirir. Sahte kod, stub veya şişirilmiş iddia yoktur.

**Durum İşaretleri**
- `[x]` Gerçek olarak yazıldı, derlendi ve doğrulandı
- `[ ]` Planlandı (hedef faz belirtildi)
- `[-]` Donanım bağımlılığı / üçüncü parti tescilli / uzun vadeli (dürüstçe kapsam dışı veya ileride)

---

## 1. Görüntüleme (Rendering), Aydınlatma, Parçacık & Son İşleme

- [x] **PBR Materyaller**: Principled Metallic/Roughness, Normal Map, Roughness Map, Ambient Occlusion (AO), Emissive, Subsurface Scattering (SSS), Procedural Noise, `.pimat` materyal varlıkları
- [x] **Planar Reflection**: Canlı ayna yansıma geçişi (göl, ıslak pist, krom yüzeyler)
- [x] **Soft Directional Shadows**: 2048×2048 depth-only 3×3 PCF yumuşak gölge haritası
- [x] **SSAO & Volumetric Sun Shafts (God Rays)**
- [x] **Emissive Bloom & ACES Filmic Tone Mapping**
- [x] **Color Grading & Post FX**: Doygunluk, kontrast, sıcaklık (temperature), Vignette, Chromatic Aberration (Scene Fringe), Radial Motion Blur
- [x] **Volumetric Clouds & Gökyüzü**: 3D raymarched eğri-dünya bulut kabuğu (Beer-Lambert + Henyey-Greenstein), Dinamik Time-of-Day, yıldızlı gece gökyüzü, Samanyolu kuşağı ve ay diski
- [x] **Volumetric Local Light Halos & Flares**: Nokta ve spot ışıkları için HDR halo + 4-noktalı diffraction star flare
- [x] **Parci GPU Parçacık Sistemi**: 16,384 canlı parçacık, 5 prosedürel şekil, türbülans, yerçekimi, sekme, velocity stretch
- [x] **Visibility / Frustum Culling & State-Sorted Draw Batching**
- [x] **Persistent Shader Cache (`DXBC`)**: `%LOCALAPPDATA%\<AppName>\ShaderCache\`
- [x] **Anti-Aliasing & Upscaling**: **16× MSAA'ya kadar** otomatik donanım sorgusu (`Off / 2x / 4x / 8x / 16x`, GPU max'e güvenli düşüş; RTX 4060 donanım sınırı `8x MSAA`) + NVIDIA DLSS Super Resolution
- [x] **Post Process Volume & Yeni Efektler**: *(Phase 13 ile aktif)* FXAA 3.11 edge smoothing, Auto Exposure (3×3 luminance grid), Screen-Space Lens Flare (4 chromatic ghost + halo from bloom bright-pass), Panini Projection (bijective zero-clamp warp)
- [x] **SSR Kontrolü (`r.ssr`)**: *(Dürüst not: mevcut `r.ssr` tam derinlik-tamponlu raymarched SSR değil, Planar Reflection karışım gücünü 0..1 ölçekler)*
- [x] **Scalability & Dynamic Resolution**: *(Phase 13 ile aktif)* `r.screenpercentage` (%50–%100 gerçek render hedefi ölçekleme), `Low / Medium / High / Epic / Cinematic` preset'leri (`View -> Scalability` + Console + MCP)
- [ ] **(İleri Faz)** Render Targets / Render-to-Texture API, Texture Streaming, Virtual Texturing, Refraction (Kırılma), Lighting Channels, Precomputed Lighting Scenarios, HDRI Backdrop, Forward/Mobile Previewer, HDR Display Output, LUT desteği, Depth of Field
- [-] **(Donanım / Uzun Vadeli)** DXR Real-Time Ray Tracing, GPU Lightmass + Multi-GPU NVLink/SLI, Offline Path Tracer, Hair & Fur (Groom) Alembic Strand Simülasyonu

---

## 2. Sanal Dünya ve Bölüm Tasarımı

- [x] **Procedural Landscape (`TerrainGenerator`)**: FBM/Ridge yükseklik haritası, biome albedo PNG, heightmap PNG, RH→LH `.obj`
- [x] **Live 3D Terrain Sculpt Brush (`TerrainSculptor`)**: Raise, Lower, Smooth, Flatten fırçaları + canlı raycast + anında GPU mesh/texture hot-reload
- [x] **Foliage & Prop Scatter**: Rüzgarlı/su-kesimli/tekerlek-ezmeli GPU çimen (`kGrassShaderSource`), `EnvironmentScatter` (çam ağacı, kaya, kasa, custom mesh, prefab) ve tıklamayla yerleştirme fırçası (`AssetPlacementDialog`)
- [x] **Water Sistemi**: Animasyonlu PBR dalgalı su shader'ı, kıyı köpüğü ve yansıma UV bozulması
- [x] **Procedural Spline Mesh (`SplineMeshGenerator`)**: Catmull-Rom eğrisinden yol (`Road`), korkuluklu/ayaklı ahşap köprü (`Bridge`), taş duvar (`StoneWall`) ve toprak patika (`DirtTrail`)
- [x] **Procedural Architecture (`BuildingGenerator`)**: *(Phase 12 ile aktif)* `AlpineCabin`, `Watchtower`, `StoneArch`, `ModernWarehouse`
- [x] **Terrain Erosion (`TerrainSculptor`)**: *(Phase 15 ile aktif)* Parçacık-damlacık Hydraulic erosion (`ApplyHydraulicErosion`) + Thermal talus erosion (`ApplyThermalErosion`), `TerrainSculptDialog` butonları & MCP `pi_erode_terrain`
- [ ] **(İleri Faz)** Level Streaming & World Composition (asenkron chunk yükleme/boşaltma), Volumetric Fog

---

## 3. Programlama, Betikleme ve Oynanış Sistemleri

- [x] **C++20 Çekirdek Mimari**: `PiCore` statik kütüphanesi, Qt6 editör, sıfır Qt'li bağımsız `PiRuntime.exe`
- [x] **Visual Blueprint (`.piblueprint`)**: Düğüm tabanlı editör + Lua 5.4.7 kod derleyicisi
- [x] **Lua 5.4.7 VM + Interactive Console REPL + Live Script Hot-Reload (`QFileSystemWatcher`)**
- [x] **Muss 0.5.0 Rust FFI**: Entegre `pi_muss_ffi.dll` ve `pi_engine.muss`
- [x] **Engine-Native Game UI / HUD Canvas (Scene v16)**: `Panel`, `Label`, `ProgressBar`, `Crosshair` (Inspector + Lua `ui_set_*` + Blueprint `UI.*` + MCP `pi_set_ui`)
- [x] **NavGrid (A* Yol Bulma)**: Yükseklik haritası/eğim/su/engel fırınlama, 8-yönlü A*, string-pulling düzleştirme, debug path çizimi
- [x] **Save / Load Game Sistemi (`SaveGame`)**: *(Phase 14 ile aktif)* `.pisave` slotları, KV (`Number`/`String`/`Bool`/`Vec3`), entity transform snapshot, Lua `save_*`, Blueprint `Save.*`
- [x] **Enhanced Input System (`EnhancedInputManager`)**: *(Phase 14 ile aktif)* `InputActionType` (`Digital`/`Axis1D`/`Axis2D`), `InputTriggerType` (`Down`/`Pressed`/`Released`/`Hold`), `InputModifier` (`Deadzone`/`Scale`/`Negate`/`Clamp`), öncelikli `InputMappingContext`, Lua `input_*`
- [x] **AI Perception & Behavior Tree (`AiSystem`)**: *(Phase 14 ile aktif)* Sight görüş konisi, Hearing işitme yarıçapı, `EmitNoise`, `OnPerceptionUpdated`, Stimuli Source, `BTSequence`/`BTSelector`/`BTInverter`/`BTCondition`/`BTAction`, Inspector + MCP `pi_set_ai` + Lua `ai_*` + canlı `'` AI debug görünümü
- [x] **Ağ ve Çok Oyunculu (`NetDriver`)**: *(Phase 16 ile aktif)* WinSock2 non-blocking UDP istemci-sunucu (`Host`/`Connect`/`Poll`/`Disconnect`), `entity.tag == "Net"` / dinamik transform replikasyonu, `RepNotify` callback, `Server`/`Client`/`NetMulticast` RPC & Lua `net_*` API *(gerçek `127.0.0.1` loopback testi geçti)*
- [ ] **(İleri Faz)** Gameplay Ability System (GAS), Python API, C++ yansıma / Subsystem mimarisi, Replication Graph

---

## 4. Animasyon, Sinematik ve 2D

- [x] **Keyframe Animation System (`.pianim`)**: Linear / EaseInOut / Step eğrileri + `TimelineWidget` Sequencer
- [x] **Spline Camera / Actor Rails**: Catmull-Rom hareket, `orientToPath`, `pingPong`, `closedLoop`
- [x] **Camera Trauma Shake, 5 Camera Bookmarks & Live Camera Preview PiP**
- [x] **Paper 2D / Sprite Component (Scene v17)**: *(Phase 15 ile aktif)* Alpha-blended billboard/world flipbook atlas quads (`cols/rows/fps/frame`), Inspector + `Entity -> Add 2D Sprite` + Lua `sprite_*` + MCP `pi_set_sprite`
- [x] **Movie Maker & Native H.264 MP4 Encoder (`CameraPath` / `VideoEncoder` / `MovieMakerDialog`)**: *(Phase 18 ile aktif)* Viewport'tan keyframe alarak Catmull-Rom kamera yolu (`.picam`) oluşturma, 3D yörünge önizleme, canlı zaman çizelgesi scrub/oynatma ve Windows Media Foundation ile yerel H.264 `.mp4` (veya PNG dizisi) video üretimi (`File -> Movie Maker (MP4 / Camera Path)...` & MCP `pi_render_movie_mp4`)
- [ ] **(İleri Faz)** Skeletal Mesh Skinning, Morph Targets, Animation Blueprints, Control Rig
- [-] **(Üçüncü Parti / Donanım)** Maya Animation Rigging Toolset (ART), Live Link Vcam iOS

---

## 5. Fizik

- [x] **NVIDIA PhysX 5.13.0** *(Phase 22 ile aktif — Jolt Physics'ten geçiş)*: Resmi kaynak koddan `/MD` statik derlenmiş `PxFoundation`, `PxPhysics`, `PxScene`, `PxCooking`, `PxDefaultCpuDispatcher`, `PxSimulationEventCallback`; Static/Kinematic/Dynamic gövdeler, 8 çarpışma şekli (`Box`, `Sphere`, `Capsule`, `Cylinder`, `TaperedCylinder`, `ConvexHull`, `TriangleMesh`, `Plane`), 4-tekerlekli raycast süspansiyon & lastik çekişli araç kontrolcüsü (anti-roll bar + 6 ileri otomatik şanzıman), `PxControllerManager` / `PxCapsuleController`, PBD/Verlet kumaş soft body, 8 `PxJoint` kısıtı (`Fixed`, `Distance`, `Hinge`, `Slider`, `Point`, `Cone`, `SwingTwist`, `SixDOF`), 3-kemikli `PxD6Joint` Ragdoll, su kaldırma kuvveti, çarpışma/trigger callback'leri ve `raycast`/`overlap` sorguları
- [ ] **(İleri Faz)** Gerçek zamanlı kırılma / destruction (mesh parçalama)

---

## 6. Ses (Audio)

- [x] **miniaudio 3D Spatial Audio Engine**: Dinleyici konumu, min/max mesafe sönümü, pitch, volume, loop, entity klipleri ve `AudioMixerWidget`
- [x] **Audio Submix Buses & DSP (`AudioEngine`)**: *(Phase 15 ile aktif)* Gerçek miniaudio `ma_sound_group` submix bus'ları (`Master/Music/SFX/Ambient`), `ma_lpf_node` Low-Pass filtre, özel `ma_node_base` Schroeder algoritmik stereo reverb (4 paralel comb + 2 seri all-pass), Audio Reverb Volumes, `AudioMixerWidget` kontrolleri & Lua `audio_set_*`
- [ ] **(İleri Faz)** Node tabanlı Sound Cue Editor, Convolution Reverb, Ambisonics, Audio Synesthesia, Quartz zamanlama, MIDI ve OSC

---

## 7. Medya, Sanal Prodüksiyon ve Yayın

- [x] **AI MCP Remote Control Server**: `http://127.0.0.1:17788/mcp` (38+ JSON-RPC aracı, sahne/render/fizik/USD/export kontrolü)
- [x] **Level Undo/Redo Snapshots (`HistoryWidget`)**
- [x] **Standalone Encrypted `.exe + game.pak` Exporter**: AES-256-GCM şifreli, sıfır Qt bağımlılıklı `PiRuntime.exe`
- [x] **Movie Render Queue**: *(Phase 16 ile aktif)* Offline PNG sequence render (Animator/Spline/TimeOfDay deterministik adım)
- [-] **(Donanım / Stüdyo)** nDisplay Multi-GPU LED Volume, OpenColorIO, WebRTC Pixel Streaming, Electra Media Player, Composure

---

## 8. İçerik Aktarımı ve Üretim Hattı

- [x] **3D Formatlar**: `.obj`, `.gltf`, `.glb`, FBX (`ufbx`), Google Draco (`.drc`), Alembic (`.abc`)
- [x] **`.zip` 3D Arşiv & Çoklu Görsel Desteği (`ZipArchive` / `ModelImporter` / `ImageIO`)**: *(Phase 19 ile aktif)* `zlib` tabanlı yerel `.zip` açıcı (Zip-Slip korumalı, CRC-32 doğrulamalı, ZIP64 uyumlu), `.gltf`/`.glb`/`.fbx`/`.obj`/`.usd*`/`.abc`/`.drc` + gömülü GLB/FBX veya harici PBR doku otomatik bağlama (`albedo`, `normal`, `roughness`, `ao`), WIC ile `.jpg`/`.jpeg`/`.bmp`/`.gif`/`.tif`/`.webp` + yerel `.tga` (uncompressed/RLE) çözümleme, `File -> Import`, sürükle-bırak, `FilePanelWidget` `ZIP` rozeti ve MCP `pi_import_model`
- [x] **OpenUSD 25.08 SDK (`PiOpenUsdBridge.dll`)**: Native `.usd`/`.usda`/`.usdc`/`.usdz` stage import/export + *(Phase 12)* `UsdUVTexture` + `UsdLuxDistantLight`/`SphereLight` tam sadakatli round-trip
- [x] **Asset Pipeline**: `.piprefab`, `.pimat`, harici `Templates/*/template.json`, sürükle-bırak `FilePanelWidget`
- [x] **Source Control**: Git (`main` dalı, temiz `.gitignore`, her faz sonunda commit)
- [-] **(Üçüncü Parti CAD)** Tescilli Datasmith eklentileri (Archicad, Revit, 3ds Max, Navisworks, SketchUp, VRED)

---

## 9. Test, Profilleme ve Hata Ayıklama

- [x] **Real-Time Performance Profiler (`ProfilerWidget`)**: Canlı FPS, frame-time grafiği, draw/tri, visible/culled, fizik gövde, Parci parçacık ve RAM takibi
- [x] **Non-Blocking Arka Plan Thread Sistemi (`AsyncTaskQueue`) & Canlı `Busy for ...` Göstergesi**: *(Phase 17 ile aktif)* Kalıcı işçi thread kuyruğu; Self-Test, Terrain/Erosion, PBR, Building, SplineMesh, NavGrid, Model Import, Draco, `.pipak` ve `ExportGameDialog` GUI thread'ini dondurmadan arka planda çalışır; `Busy for X.Xs — <Görev>` durum çubuğu göstergesi + UI watchdog
- [x] **`PiCrashHandler.exe`**: Native Win32 SEH minidump + register + stack trace raporlayıcı
- [x] **Multi-Backend RHI (`IRenderer` / `CreateRenderer`)**: *(Phase 20 ile aktif)* Tek birleşik arayüz altında canlı backend değiştirme (`View -> Graphics Backend`, `--backend <ad>`, MCP `pi_set_graphics_backend`): **DirectX 12** (ana, tam özellikli), **DirectX 11** (SM 5.0 PBR + 2048×2048 PCF gölge + MSAA + bulutlu gökyüzü), **Vulkan 1.4** (SPIR-V `glslc` pipeline'ları, PBR + gökyüzü + gizmo/grid + readback), **OpenGL 4.6 Core** (GLSL PBR + `glClipControl` + gökyüzü + gizmo/grid + readback), **Apple Metal 3** (`MetalRenderer.mm` + `PiMetalShaders.metal`; Windows üzerinde dürüst macOS-only uyarısı)
- [x] **Çapraz Platform Build & Export (`CMakePresets.json` / `Platform/*`)**: *(Phase 21 ile aktif)* **Android** (Gradle 8.7 + `NativeActivity` + NDK `CMakeLists.txt` + `PiAndroidMain.cpp` + gömülü `assets/game.pak`), **Linux x64** (`build_linux.sh` + `main_posix.cpp` + `launch.sh` + `.desktop` + POSIX UDP `NetDriver` + Xlib Vulkan), **macOS Universal** (`build_macos.sh` + `Info.plist.in` + `.app` paketi + `MetalRenderer.mm`). `ExportGameDialog` ve MCP `pi_export_game` `platform: windows|android|linux|macos` destekler.
- [x] **`EngineSelfTest`**: 32 otomatik test suite'i (`SceneGraph` → `MovieRenderQueue` → `UdpNetDriverReplicationAndRpc` → `AsyncTaskQueueAndMsaa` → `SceneLookupIndexAndFastObj` → `CinematicCameraPathAndMp4Encoder` → `ZipModelAndMultiFormatImageImport` → `CameraFlyLookAndMovement` → `MultiBackendRendererFactoryAndParity` → `CrossPlatformBuildTemplatesAndPresets` → `NvidiaPhysXSimulationAndQueries`)
- [x] **Console Variables (`CVars`) & Scene Statistics Panel (`SceneStatsWidget`)**: *(Phase 13 ile aktif)* `r.fxaa`, `r.lensflare`, `r.autoexposure`, `r.panini`, `r.ssr`, `r.screenpercentage`, `r.scalability`, `r.bloom`, `r.shadows`, `r.clouds`, `r.ssao`, `r.vignette`, `stat fps/unit/scene`, `help`, `cvar list`, Lua `cvar_set/get`, MCP `pi_console_cmd`
- [x] **Runtime AI Debug Overlay (`'` tuşu)**: *(Phase 14 ile aktif)* 3D görüş konisi (yeşil/kırmızı), işitme yarıçapı (cyan), algılanan hedef çizgisi ve ses/uyaran halkaları

---

## Uygulama Planı (Sprint Sırası)

| Faz | Kapsam | Durum |
|-----|--------|-------|
| **Phase 12** | OpenUSD `UsdUVTexture` + `UsdLux` tam sadakat, `BuildingGenerator` (Cabin/Watchtower/Arch/Warehouse), köprü ayak + gece grid cilası, 15/15 Self-Test | ✅ Tamamlandı |
| **Phase 13** | Console Variables (`CVars`), FXAA, Auto Exposure, Lens Flare, Panini Projection, Screen Percentage (%50–100), Scalability preset'leri, `SceneStatsWidget`, `pi_console_cmd`, 16/16 Self-Test | ✅ Tamamlandı |
| **Phase 14** | `SaveGame` (`.pisave`), `EnhancedInput` (contexts/modifiers/triggers), `AiSystem` (Sight/Hearing + BehaviorTree + `'` 3D AI debug overlay), 19/19 Self-Test | ✅ Tamamlandı |
| **Phase 15** | Hydraulic/Thermal Terrain Erosion, miniaudio Submix+LPF+Schroeder Reverb DSP, Paper 2D Flipbook Sprites (Scene v17), 22/22 Self-Test | ✅ Tamamlandı |
| **Phase 16** | `MovieRenderQueue` (PNG sequence exporter), WinSock2 UDP `NetDriver` (replikasyon, `RepNotify`, RPC), standalone export doğrulaması, 24/24 Self-Test | ✅ Tamamlandı |
| **Phase 17** | 16× MSAA donanım sorgusu, `AsyncTaskQueue` işçi thread kuyruğu, 11 ağır işlemin arka plana alınması, canlı `Busy for X.Xs` UI göstergesi, 25/25 Self-Test | ✅ Tamamlandı |
| **Phase 18** | Cinematic `CameraPath` (`.picam` Catmull-Rom), yerel Windows Media Foundation H.264 `.mp4` `VideoEncoder`, interaktif `MovieMakerDialog`, 3D kamera yolu önizleme & `pi_render_movie_mp4`, 27/27 Self-Test | ✅ Tamamlandı |
| **Phase 22** | Resmi **NVIDIA PhysX 5.13.0** kaynak kodundan `/MD` statik derleme & Jolt Physics'ten tam geçiş (`PhysicsWorld.cpp` pImpl, 8 şekil, 8 joint, 4-tekerlek raycast araç, `PxCapsuleController`, PBD/Verlet kumaş, 3-kemik Ragdoll, buoyancy, sorgular), 32/32 Self-Test | ✅ Tamamlandı |
