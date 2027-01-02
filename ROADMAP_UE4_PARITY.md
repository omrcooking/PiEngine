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
| AI MCP Sunucusu | Çalışıyor | `http://127.0.0.1:17788/mcp` üzerinden sahne, script, build ve `pi_run_self_test` (**39/39**). |

---

## 2. Görüntüleme (Rendering) ve Gölgelendiriciler

| Özellik | Durum | Gerçek Detay |
|---|---|---|
| DirectX 12 (`DX12Renderer`) | Çalışıyor | **Birincil shipping RHI.** PBR, yumuşak yönlü gölge haritası, planar reflection (`r.planarMix`), emissive bloom, ACES filmic tonemap, volumetrik bulutlar, yağmur, çim, parçacıklar, 1x–16x MSAA. |
| Ayrı HLSL shader dosyaları | Çalışıyor | `Source/Shaders/DX12/*.hlsl` (build sırasında `cmake/EmbedDX12Shaders.cmake` ile gömülür). |
| **DXR 1.1 Inline Ray Tracing (`RayQuery`)** | Çalışıyor | Gerçek donanım BLAS/TLAS hızlandırma yapıları + `cs_6_5` `RayTracing.hlsl` ile güneş gölge ışını (`r.rt.shadows`), 4-ray hemisphere AO (`r.rt.ao`), **TLAS `InstanceID` tabanlı hit-colored yansımalar (`r.rt.reflections`)**, deforme mesh BLAS invalidation ve `SceneStatsWidget` canlı DXR durumu. **1x MSAA / DLSS modunda ve DXR 1.1 destekli GPU'larda aktiftir.** |
| Full Mipmap Chain (DX12) | Çalışıyor | `ImageIO::BuildMipChain` ile 2×2 box-filter tam mipmap zinciri (`1×1`'e kadar) hem senkron hem async texture streaming yüklemelerinde aktif. |
| NVIDIA DLSS Super Resolution | Çalışıyor | Opsiyonel (`nvngx_dlss.dll` sürüm paketine dahil değildir; yoksa editör çökmeden hata verir). |
| Shader Cache | Çalışıyor | `<proje_root>\Compiled\ShaderCache\` (editör) ve `%LOCALAPPDATA%\<oyun>\ShaderCache\` (runtime). |
| FXAA, Lens Flare, Auto Exposure, Panini, Vignette | Çalışıyor | Post-process geçişinde `r.fxaa`, `r.lensflare`, `r.autoexposure`, `r.panini`, `r.vignette`. |
| DX11 Backend | Kısmi / Deneysel | Windows yedek RHI; temel PBR/gölge + sky-gradient specular IBL var, DX12 özellik paritesi yok. |
| Vulkan Backend | Kısmi / Deneysel | Temel lit mesh çizimi + sky-gradient specular IBL var; gölge, bulut, ray tracing yok. |
| OpenGL / Metal Backend | Yok (Pasif) | Editör menüsünden kaldırıldı; kaynak kodları arşiv olarak duruyor. |
| Path Tracer / GPU Lightmass | Yok | Gerçeklenmedi. |
| Ray-traced GI / Translucent RT | Yok | Mevcut DXR 1.1 **gölge ışını + hemisphere AO + hit-colored yansıma** yapar; GI ve saydam RT yok. |
| Virtual Texturing / Texture Streaming | Yok | Gerçeklenmedi. |
| Hair/Fur (Groom) Simülasyonu | Yok | Gerçeklenmedi. |

---

## 3. Fizik (**%100 NVIDIA PhysX 5.13.0**)

> **JoltPhysics tamamen kaldırıldı.** `ThirdParty/JoltPhysics` dizini silindi ve tüm yorum/şablon referansları temizlendi.

| Özellik | Durum | Gerçek Detay |
|---|---|---|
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
| **Android** | Kısmi / Deneysel | GLES3 görsel önizleme APK export (oynanış scripti, PhysX ve ses runtime henüz bağlı değil). |
| **Linux / macOS** | Yok (İskelet) | Sadece paketleme/derleme iskeleti var; `World::Tick` oynanış döngüsü bağlı değil. |

---

## Sıradaki Gerçek Öncelikler (E1 İçi)
1. **DXR 1.1 geliştirmesi:**
   - MSAA > 1x açıkken derinlik çözümlemesi veya DXR uyarısının status bar'da gösterilmesi.
   - Gerçek ray-traced reflection (roughness tabanlı 1 ışın + temporal birikim).
   - Dinamik/deforme edilen mesh'ler için BLAS güncelleme (`UPDATE` flag).
2. **Android / Linux / macOS:** Android'de PhysX + Lua + miniaudio + `World::Tick` entegrasyonu (önce `PhysicsWorld` arayüzünün `Entity`'den ayrılması gerekir).
3. **Otomatik test kapsamı:** Headless DX12 + DXR 1.1 doğrulama testi ve `.piscene` v18 regresyon testlerinin genişletilmesi.
4. **Materyal & İçerik Araçları:** Materyal önizleme/editörü ve daha temiz `Template` doğrulamaları.
