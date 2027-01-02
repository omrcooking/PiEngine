# Pi Engine — Gerçek Yol Haritası (v2027.1.0)

> Bu doküman sahte/aspirasyonel özellik listesi değildir. Yalnızca **gerçekte kodda bulunan**, **derlenen** ve **doğrulanan** sistemleri gösterir.
>
> **Fizik motoru:** **%100 NVIDIA PhysX 5.13.0** (statik `/MD`). **`ThirdParty/JoltPhysics` tamamen silinmiştir**; projede JoltPhysics kodu, bağımlılığı veya seçeneği yoktur.
>
> **Aktif ürün kapsamı (`E1`):** PC diorama / araç / mimari görselleştirme sandbox'ı.

---

## Durum Açıklaması
- **Çalışıyor** — Kodda var, derleniyor ve runtime/self-test ile doğrulandı.
- **Kısmi / Deneysel** — Çalışan bir temeli var ama eksik veya DX12 seviyesinde değil.
- **Yok** — Bilinçli olarak kapsam dışı veya henüz uygulanmadı.

---

## 1. Çekirdek ve Sahne Mimarisi

| Özellik | Durum | Gerçek Detay |
|---|---|---|
| `World::Tick` tek simülasyon döngüsü | Çalışıyor | Qt6 ve Win32 bağımsız `Source/Core/World.hpp/.cpp`; hem editör hem `PiRuntime.exe` aynı döngüyü kullanır. 300-frame determinizm testi mevcut (#35). |
| `.piscene` serileştirme | Çalışıyor | **v18 chunked format** (`LGHT`, `PHYS`, `ENTT`, `END!`, bilinmeyen chunk'ları atlar). Eski v1..v17 okuyucu dondurulmuştur (#36). |
| Entity hiyerarşisi (parent/child) | Çalışıyor | Dünya/lokal dönüşüm, child gizmo sürükleme, picking, kamera takip/kilit. |
| Undo / Redo & Autosave | Çalışıyor | Editörde komut geçmişi ve otomatik kayıt. |
| `PiPacker` (`.pak`) | Çalışıyor | AES-256-GCM şifreli ve zlib sıkıştırmalı arşivleme (`Source/Packer/`). |
| `PiCrashHandler.exe` | Çalışıyor | Native Win32 SEH minidump, stack trace ve son log raporu. |
| AI MCP Sunucusu | Çalışıyor | `http://127.0.0.1:17788/mcp` üzerinden sahne, script, build ve `pi_run_self_test` (**43/43**). |

---

## 2. Görüntüleme (Rendering) ve Gölgelendiriciler

| Özellik | Durum | Gerçek Detay |
|---|---|---|
| DirectX 12 (`DX12Renderer`) | Çalışıyor | **Birincil shipping RHI.** PBR, yumuşak yönlü gölge haritası, planar reflection (`r.planarMix`), emissive bloom, ACES filmic tonemap, volumetrik bulutlar, yağmur, çim, parçacıklar, 1x–16x MSAA. |
| Ayrı HLSL shader dosyaları | Çalışıyor | `Source/Shaders/DX12/*.hlsl` (build sırasında `cmake/EmbedDX12Shaders.cmake` ile gömülür). |
| **DXR 1.1 Inline Ray Tracing (`RayQuery`)** | Çalışıyor | Gerçek donanım BLAS/TLAS hızlandırma yapıları + `cs_6_5` `RayTracing.hlsl` ile güneş gölge ışını (`r.rt.shadows`), 4-ray hemisphere AO (`r.rt.ao`), **TLAS `InstanceID` tabanlı hit-colored yansımalar (`r.rt.reflections`)**, **temporal birikim (`r.rt.temporal`)**, dinamik mesh **`ALLOW_UPDATE`/`PERFORM_UPDATE`**, editör durum çubuğu uyarısı ve `SceneStatsWidget` canlı DXR durumu. **1x MSAA / DLSS modunda ve DXR 1.1 destekli GPU'larda aktiftir.** |
| Full Mipmap Chain (DX12) | Çalışıyor | `ImageIO::BuildMipChain` ile 2×2 box-filter tam mipmap zinciri (`1×1`'e kadar) hem senkron hem async texture streaming yüklemelerinde aktif. |
| NVIDIA DLSS Super Resolution | Çalışıyor | Opsiyonel (`nvngx_dlss.dll` sürüm paketine dahil değildir; yoksa editör çökmeden hata verir). |
| Shader Cache | Çalışıyor | `<proje_root>\Compiled\ShaderCache\` (editör) ve `%LOCALAPPDATA%\<oyun>\ShaderCache\` (runtime). |
| FXAA, Lens Flare, Auto Exposure, Panini, Vignette | Çalışıyor | Post-process geçişinde `r.fxaa`, `r.lensflare`, `r.autoexposure`, `r.panini`, `r.vignette`. |
| DX11 Backend | Çalışıyor | Windows RHI: PBR, **2048×2048 PCF yönlü gölge**, sky-gradient specular IBL, tam mipmap zinciri, 8 yerel ışık, procedural sky/bulutlar, ACES (`FL 11.1`, RTX 4060 canlı doğrulandı). |
| Vulkan Backend | Çalışıyor | **Vulkan 1.4:** PBR, **2048×2048 `D32_SFLOAT` PCF yönlü gölge** (`shadow.vert`/`shadow.frag` SPIR-V), sky-gradient specular IBL, tam mipmap zinciri (`VK_LOD_CLAMP_NONE`), 8 yerel ışık, procedural sky/bulutlar, ACES (RTX 4060 canlı doğrulandı). |
| OpenGL Backend | Çalışıyor | **OpenGL 4.6:** PBR, **2048×2048 `GL_DEPTH_COMPONENT24` PCF yönlü gölge**, sky-gradient specular IBL, tam mipmap zinciri (`GL_LINEAR_MIPMAP_LINEAR`), 8 yerel ışık, procedural sky/bulutlar, ACES (RTX 4060 canlı doğrulandı). |
| Metal Backend | Yok (Pasif) | macOS gerektirir; Windows'ta devre dışı. |
| Path Tracer / GPU Lightmass | Yok | Gerçeklenmedi. |
| Ray-traced GI / Translucent RT | Yok | Mevcut DXR 1.1 **gölge ışını + hemisphere AO + hit-colored yansıma** yapar; GI ve saydam RT yok. |
| Virtual Texturing / Texture Streaming | Yok | Gerçeklenmedi. |
| Hair/Fur (Groom) Simülasyonu | Yok | Gerçeklenmedi. |

---

## 3. Fizik (**%100 NVIDIA PhysX 5.13.0**)

> **JoltPhysics tamamen kaldırıldı.** `ThirdParty/JoltPhysics` dizini silindi ve tüm yorum/şablon referansları temizlendi.

| Özellik | Durum | Gerçek Detay |
|---|---|---|
| `IPhysicsWorld` soyut arayüzü | Çalışıyor | `Source/Core/IPhysicsWorld.hpp` — PhysX header sızıntısı olmayan polimorfik arayüz (`PhysicsWorld` uygular, %100 NVIDIA PhysX 5.13.0). |
| Rigid body (Static / Kinematic / Dynamic) | Çalışıyor | `PxFoundation`, `PxPhysics`, `PxScene`, `PxCooking`, `PxDefaultCpuDispatcher`. |
| Çarpışma şekilleri | Çalışıyor | Box, Sphere, Capsule, Cylinder, TaperedCylinder, ConvexHull, TriangleMesh, Plane. |
| Araç fiziği | Çalışıyor | 4-tekerlek raycast süspansiyon, lastik çekişi, anti-roll bar, otomatik şanzıman. |
| Karakter kontrolcüsü | Çalışıyor | `PxControllerManager` / `PxCapsuleController`. |
| Kısıtlar (Joints) | Çalışıyor | Fixed, Distance, Hinge, Slider, Point, Cone, SwingTwist, SixDOF. |
| Soft body / Kumaş | Kısmi / Deneysel | Basit PBD/Verlet kumaş simülasyonu (PhysX Cloth değil). |
| Ragdoll | Kısmi / Deneysel | 3-kemikli `PxD6Joint` temeli (tam skeletal mesh rig yok). |
| Su kaldırma (Buoyancy) & sorgular | Çalışıyor | `raycast`, `overlap`, çarpışma/trigger callback'leri. |
| Chaos Physics | Yok | Kullanılmıyor. |

---

## 4. Betikleme, Blueprint ve Oynanış

| Özellik | Durum | Gerçek Detay |
|---|---|---|
| Lua 5.4.7 | Çalışıyor | Birincil gömülü betik dili (`on_start`, `on_update`, entity/physics/audio/input/HUD API). C++ exception uyumlu derleme (longjmp yok). |
| Muss 0.5.0 (Rust FFI) | Kısmi / Deneysel | `pi_muss_ffi.dll` köprüsü çalışıyor, ikincil/deneysel. |
| Blueprint görsel editörü | Çalışıyor | `.piblueprint` grafik editörü, Lua kod üretimi. |
| Enhanced Input & SDL3 | Çalışıyor | Klavye/fare/gamepad, action/axis önceliklendirme. |
| Save / Load (`SaveGame`) | Çalışıyor | Dosya tabanlı kayıt/yükleme. |
| NavGrid / AI Perception | Çalışıyor (Temel) | A* yol bulma, dinamik engel (`SetObstacleCircle`, `SetObstacleBox`, `IsPointWalkable`) ve görüş/ses algılama. |
| UDP Networking (`NetDriver`) | Kısmi / Deneysel | 1200B parçalama temeli; tam replikasyon/RPC/Replication Graph yok. |
| Gameplay Ability System (GAS) | Yok | `E1` kapsamı dışında. |

---

## 5. Ses, Varlık (Asset) ve İçerik Hattı

| Özellik | Durum | Gerçek Detay |
|---|---|---|
| `AudioEngine` (`miniaudio` 0.11.26) | Çalışıyor | Music/SFX/Ambient bus'ları, LPF, Schroeder reverb, 3D konumsal ses. |
| Model yükleme | Çalışıyor | `.obj`, `.gltf`/`.glb` (Draco 1.5.9 destekli), `.fbx` (`ufbx`), `.abc` (`Alembic`), `.drc`, `.zip` içe aktarma. |
| OpenUSD 25.08 | Çalışıyor | Opsiyonel `PiOpenUsdBridge.dll` köprüsü. |
| Font (`FreeType` 2.13.3) | Çalışıyor | Inter SDF/atlas, Türkçe + ASCII + UI sembolleri. |
| Texture / Görsel IO | Çalışıyor | `libpng` + `zlib` + WIC + TGA. |
| Skeletal Mesh / Anim Blueprint / Control Rig | Yok | `E1` kapsamı dışında. |
| Sound Cue Node Editörü / Convolution Reverb / MIDI / OSC | Yok | Gerçeklenmedi. |
| nDisplay / Live Link / Composure / Pixel Streaming | Yok | Gerçeklenmedi. |

---

## 6. Platform Durumu

| Platform | Durum | Gerçek Detay |
|---|---|---|
| **Windows x64** | Çalışıyor | Birincil oynanabilir platform (`PiEngine.exe` editör + Qt6'sız `PiRuntime.exe`). |
| **Android** | Çalışıyor (`arm64-v8a` derleme) | **NDK r27c (`27.2.12479018`)** ile **NVIDIA PhysX 5.13.0** (`libPhysX*_static_64.a`, 419/419) ve **`libpi_runtime.so` (8.81 MB, ELF64 AArch64)** hatasız derlenip linklendi (`GLES3` 2048×2048 PCF gölge + PBR + sky IBL + mipmap + `Lua 5.4.7` + `miniaudio` + `Vulkan` + `Draco` + `Alembic` + `FreeType` + `SDL3`). |
| **Linux / macOS** | Kısmi (Headless) | `main_posix.cpp` artık `WorldSubsystems` + `World::Tick` ile bağlı (`--tick-frames N`); pencere/RHI sunumu henüz Windows dışında tamamlanmadı. |

---

## Tamamlanan E1 Öncelikleri (`v2027.1.0f4` – `v2027.1.0f10`)
- [x] **DXR 1.1 Inline Ray Tracing (`RayQuery`):** Güneş gölge ışını, 4-ray hemisphere AO, TLAS `InstanceID` renkli yansımalar, **temporal birikim (`r.rt.temporal`)**, dinamik **`ALLOW_UPDATE`/`PERFORM_UPDATE`** BLAS, editör durum çubuğu uyarısı ve `SceneStatsWidget` canlı DXR göstergesi.
- [x] **Tam Mipmap Zinciri (DX12):** `ImageIO::BuildMipChain` ile hem senkron hem async doku yüklemelerinde tam mipmap zinciri.
- [x] **DX11 / Vulkan Specular IBL:** Fiziksel sky-gradient Fresnel yansıması (SPIR-V dahil).
- [x] **Dinamik `NavGrid` Engelleri:** `SetObstacleCircle`, `SetObstacleBox`, `IsPointWalkable`.
- [x] **%100 NVIDIA PhysX 5.13.0 & `IPhysicsWorld`:** `ThirdParty/JoltPhysics` ve tüm referanslar silindi; soyut `IPhysicsWorld` arayüzü eklendi.
- [x] **POSIX `World::Tick`:** `main_posix.cpp` ortak `World::Tick` döngüsüne bağlandı.
- [x] **Materyal & Regresyon Testleri:** `MaterialAsset::ValidateAndNormalize`, `.piscene` v18 bozuk/kesik dosya reddi ve şablon doğrulaması (**43/43 PASS**).

## Kalan Açık Konular (E1 Dışı / Cihaz-SDK Bağımlı)
- **Android gerçek cihazda APK çalıştırma testi:** `libpi_runtime.so` (8.81 MB, AArch64, PhysX 5.13.0 statik) derlendi; fiziksel cihaz/emülatör üzerinde çalışma zamanı doğrulaması bekliyor.
- **PhysX Linux & Darwin:** `ovphysx-0.8.1` Linux `x86_64` ve `aarch64` hazır paketleri `ThirdParty/PhysX/prebuilt/` altında mevcut. Darwin/macOS için NVIDIA hazır ikili yayınlamıyor (macOS makinede kaynaktan derleme gerekir).
- **Linux / macOS pencere & RHI sunumu:** Native X11/Wayland/Metal yüzeylerinde tam grafik doğrulaması.
- **E2 kapsamı (bilinçli olarak kapsam dışı):** Skeletal mesh, animation graph, Control Rig, GAS, tam UDP Replication Graph, path tracer.
