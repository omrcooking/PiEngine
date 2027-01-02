# Pi Engine — Üçüncü Parti Kütüphane Envanteri ve Entegrasyon Yol Haritası

> **Mevcut `ThirdParty/` durumu (doğrulanmış — v2027.1.0f67):** `alembic`, `asio`, `astc-encoder`, `box2d` (2D Paper2D), `brotli`, `Catch2`, `Clipper2`, `DirectXMath`, `DirectXTex`, `DLSS`, `double-conversion`, `draco`, `easywsclient`, `etcpak` (ETC2 + BC7), `freetype`, `glslang`, `harfbuzz`, `Imath`, `libatomic_ops`, `libjpeg-turbo`, `libpng`, `libtess2`, `libwebm`, `libyaml`, `lmdb`, `ltc_code`, `lua`, `lz4`, `mbedtls`, `meshoptimizer`, `mikktspace`, `miniaudio`, `muss`, `ogg`, `OpenUSD`, `PhysX` (**5.13.0 — %100 tek 3D fizik motoru**), `rapidjson`, `re2`, `recastnavigation`, `RectangleBinPack`, `renderdoc`, `SDL3`, `smol-v`, `snprintf`, `sparsehash`, `SPIRV-Cross`, `sqlite`, `stb`, `tiny-regex-c`, `TinySHA1`, `tinyexr`, `tinyxml2`, `tlsf`, `ufbx`, `utfcpp`, `vorbis`, `voronoi`, `Vulkan-Headers`, `xatlas`, `xxHash`, `yoga`, `zlib` ve `Resources/Inter.ttf`.
>
> Aşağıdaki tüm kütüphaneler kullanıcının belirttiği 8 kategoriye göre eksiksiz kaydedilmiştir. Çakışan/aynı işi yapan kütüphaneler (ör. 3 farklı JPEG veya 3 farklı ETC sıkıştırıcı) faz planında tek **birincil** seçim + isteğe bağlı alternatif olarak işaretlenmiştir.

---

## Faz Yol Haritası (Mermaid)

```mermaid
flowchart LR
    F1["Faz 1: Shader, Geometry & Test\n(glslang, SPIRV-Cross, meshoptimizer, mikktspace, Catch2)"] --> F2["Faz 2: Texture & Işıklandırma\n(astc-encoder, bc7e, DirectXTex, xatlas, tinyexr)"]
    F2 --> F3["Faz 3: Veri, Sıkıştırma & Metin\n(lz4, brotli, xxHash, rapidjson, HarfBuzz, yoga-layout)"]
    F3 --> F4["Faz 4: Görsel, Ses, Video & Navigasyon\n(stb, libvorbis, libvpx, recastnavigation, Box2D)"]
    F4 --> F5["Faz 5: Ağ, Güvenlik & Altyapı\n(Asio, curl, OpenSSL/mbed TLS, SQLite, oneTBB, TLSF)"]
    F5 --> F6["Faz 6: İleri RT, WebGPU & Runtime\n(OIDN, embree, RadeonRays, dawn/tint, Mono/Node.js)"]
```

---

## 1. Grafik, Işıklandırma ve Shader

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **Vulkan-Headers** | **Mevcut (Bağlı)** | `ThirdParty/Vulkan-Headers/include` bağımsız vendored olarak eklendi. | Faz 1 |
| **glslang** | **Mevcut (Bağlı)** | `GlslangCompiler` (runtime GLSL → SPIR-V → `SPIRV-Cross` uçtan uca) + Catch2 testi geçti. | Faz 1 |
| **SPIRV-Cross** | **Mevcut (Bağlı)** | `ShaderCrossCompiler` (gerçek Vulkan SPIR-V → GLSL 450 / HLSL SM6 / Metal MSL) + Catch2 testi geçti. | Faz 1 |
| **smol-v** | **Mevcut (Bağlı)** | `MeshToolkit::CompressSpirv` / `DecompressSpirv` + Catch2 testi geçti. | Faz 1 |
| **DirectX** | Mevcut (Windows SDK) | DX12/DX11 + DXR 1.1 aktif. | Mevcut |
| **DirectXTex** | **Mevcut (Bağlı)** | Windows'ta DX12 + DX11 destekli `DirectXTex` statik kütüphane olarak bağlandı. | Faz 2 |
| **bc7e** | **Mevcut (Bağlı)** | `TextureCompressToolkit::CompressBc7` (`etcpak/bc7enc.cpp`) + Catch2 testi geçti. | Faz 2 |
| **astc-encoder** | **Mevcut (Bağlı)** | `TextureCompressToolkit::CompressAstc4x4` (v6.0.0 SSE4.1/NEON) + Catch2 testi geçti. | Faz 2 |
| **etcpak** | **Mevcut (Bağlı)** | `TextureCompressToolkit::CompressEtc2Rgb` + Catch2 testi geçti. | Faz 2 |
| **ETCPACK** | İsteğe bağlı | `etcpak` ile çakışır (referans / doğrulama). | Faz 6 |
| **etc2comp** | İsteğe bağlı | `etcpak` ile çakışır (yüksek kalite offline bake). | Faz 6 |
| **Crunch** | İsteğe bağlı | DXT/CRN süper-sıkıştırma (BC7/ASTC öncelikli). | Faz 6 |
| **ISPCTextureCompressor** | Planlanıyor | SIMD/ISPC hızlandırmalı BC/ASTC bake. | Faz 2 |
| **CubeMapGen** | Planlanıyor | IBL irradiance / prefiltered cubemap üretimi. | Faz 2 |
| **ltc_code** | **Mevcut (Bağlı)** | `AreaLightLtc` (GGX LTC matrix/magnitude LUT, `PackInverseMatrixLutRGBA32F`, Heitz 2016 `EvaluateQuadFormFactor`) + Catch2 testi geçti. | Faz 2 |
| **renderdoc** | **Mevcut (Bağlı)** | `RenderDocHook` (`ThirdParty/renderdoc/renderdoc_app.h`) + `Tools -> Capture GPU Frame (RenderDoc)`. | Faz 2 |
| **OpenImageDenoise** | Planlanıyor | Offline path-trace / lightmap / RT gürültü giderme. | Faz 6 |
| **embree** | Planlanıyor | CPU ray tracing / offline lightmap bake (donanım DXR 1.1 yanına). | Faz 6 |
| **RadeonRays** | Planlanıyor | GPU/CPU alternatif BVH lightmap ışın izleme. | Faz 6 |
| **dawn/tint** | Planlanıyor | WebGPU (WGPU) ve WGSL shader derleme/arka uç desteği. | Faz 6 |
| **HLSLcc** | İsteğe bağlı | Eski DXBC→GLSL çevirici (`SPIRV-Cross` öncelikli). | Faz 6 |
| **MojoShader** | İsteğe bağlı | Eski SM1–3 HLSL araçları (DX12/Vulkan'da öncelik düşük). | Faz 6 |

---

## 2. Geometri, Mesh, Fizik ve Matematik

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **meshoptimizer** | **Mevcut (Bağlı)** | `MeshToolkit::OptimizeMesh` / `SimplifyMesh` + Catch2 testi geçti. | Faz 1 |
| **mikktspace** | **Mevcut (Bağlı)** | `MeshToolkit::GenerateTangents` + Catch2 testi geçti. | Faz 1 |
| **xatlas** | **Mevcut (Bağlı)** | `AtlasToolkit::GenerateLightmapAtlas` (UV2) + Catch2 testi geçti. | Faz 2 |
| **RectangleBinPack** | **Mevcut (Bağlı)** | `AtlasToolkit::PackRectangles` (`MaxRectsBinPack`) + Catch2 testi geçti. | Faz 2 |
| **recastnavigation** | **Mevcut (Bağlı)** | `RecastNavMesh` (3D NavMesh + Detour A* yol bulma) + Catch2 testi geçti. | Faz 4 |
| **Box2D** | **Mevcut (Bağlı)** | `Physics2DWorld` (v2.4.2, yalnızca 2D/Paper2D; 3D tamamen **PhysX 5.13.0**) + Catch2 testi geçti. | Faz 4 |
| **clipper** | **Mevcut (Bağlı)** | `DataFormatToolkit::InflatePolygon2D` (`Clipper2`) + Catch2 testi geçti. | Faz 4 |
| **libtess2** | **Mevcut (Bağlı)** | `Geometry2DToolkit::TriangulatePolygon` + Catch2 testi geçti. | Faz 4 |
| **voronoi** | **Mevcut (Bağlı)** | `Geometry2DToolkit::GenerateVoronoiSiteEdges` (`jc_voronoi.h`) + Catch2 testi geçti. | Faz 4 |
| **Sobol** | **Mevcut (Bağlı)** | `AtlasToolkit::Sobol2D` (Bratley-Fox low-discrepancy) + Catch2 testi geçti. | Faz 2 |
| **double-conversion** | **Mevcut (Bağlı)** | `DataFormatToolkit::DoubleToShortestString` / `StringToDouble` + Catch2 testi geçti. | Faz 3 |
| **Creating efficient triangle strips** | İsteğe bağlı | Eski GPU strip optimizasyonu (`meshoptimizer` ile büyük ölçüde kapsanır). | Faz 6 |
| **erich666/jgt-code** | İsteğe bağlı | Referans geometri/kesişim rutinleri. | Faz 6 |
| **GKlib** | İsteğe bağlı | `METIS` bağımlılığı. | Faz 6 |
| **METIS** | İsteğe bağlı | Mesh/graph bölümleme (büyük dünya streaming / cluster). | Faz 6 |
| **Particle Trimmer** | Planlanıyor | Parçacık overdraw kırpma (flipbook alpha bounding polygon). | Faz 4 |
| **RadixRedux** | İsteğe bağlı | Hızlı radix sort (`std::sort` yerine büyük draw list / particle sort). | Faz 6 |

---

## 3. Görsel, Ses ve Video

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **libpng** | **Mevcut (Bağlı)** | `ThirdParty/libpng` v1.6.59 (`zlib` destekli). | Mevcut |
| **stb** | **Mevcut (Bağlı)** | `DataToolkit::PerlinNoise2D` (`stb_perlin.h`) + Catch2 testi geçti. | Faz 4 |
| **tinyexr** | İndirildi (Include yolu eklendi) | `ThirdParty/tinyexr` include yolunda; HDR `.exr` wrapper sonraki adımda. | Faz 2 |
| **libjpeg-turbo** | **Mevcut (Bağlı)** | `JpegCodec` (v3.0.4 TurboJPEG SIMD x64) → `ImageIO::LoadImageFromMemory`, `SaveJpeg`, `SaveAuto` (DX12/Vulkan/Editor ekran görüntüsü) + Catch2 testi geçti. | Faz 4 |
| **jpeg-compressor** | İsteğe bağlı | Hafif gömülü JPEG (`libjpeg-turbo` ile çakışır). | Faz 6 |
| **FreeImage** | İsteğe bağlı | Geniş eski format desteği (lisans & boyut nedeniyle ikincil). | Faz 6 |
| **libogg** | **Mevcut (Bağlı)** | `ThirdParty/ogg` (1.3.6) statik kütüphane olarak bağlandı. | Faz 4 |
| **libvorbis** | **Mevcut (Bağlı)** | `vorbis`, `vorbisenc`, `vorbisfile` (1.3.7) + Catch2 testi geçti. | Faz 4 |
| **LAME** | Planlanıyor | MP3 encode (video/ses dışa aktarma; lisans notu korunacak). | Faz 4 |
| **libvpx** | Planlanıyor | VP8/VP9 video codec (WebM). | Faz 4 |
| **libwebm** | **Mevcut (Bağlı)** | `WebmToolkit` (`mkvmuxer` + `mkvparser`) + Catch2 EBML testi geçti. | Faz 4 |
| **libtheora** | İsteğe bağlı | Ogg Theora video (`libvpx` öncelikli). | Faz 6 |

---

## 4. Yazı Tipi, Metin ve Arayüz

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **FreeType** | **Mevcut (Bağlı)** | `ThirdParty/freetype` v2.13.3. | Mevcut |
| **Inter fontu** | **Mevcut (Bağlı)** | `Resources/Inter.ttf` (`LICENSE-Inter-OFL.txt`). | Mevcut |
| **HarfBuzz** | **Mevcut (Bağlı)** | `TextShaper::ShapeUtf8WithFontFile` (Türkçe UTF-8 + `Inter.ttf`) + Catch2 testi geçti. | Faz 3 |
| **ICU** | Planlanıyor | Unicode bidi, yerel ayar (locale), karakter sınıflandırma. | Faz 3 |
| **emoji-segmenter** | Planlanıyor | Renkli emoji koşu ayrıştırma (HarfBuzz/UI metin hattı). | Faz 3 |
| **yoga-layout** | **Mevcut (Bağlı)** | `UiCacheToolkit::ComputeFlexRowLayout` (v3.2.0 `yogacore`) + Catch2 testi geçti. | Faz 3 |

---

## 5. Sıkıştırma, Özet ve Veri

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **zlib** | **Mevcut (Bağlı)** | `ThirdParty/zlib` v1.3.1 (`.pak`, PNG, FreeType). | Mevcut |
| **lz4** | **Mevcut (Bağlı)** | `DataToolkit::CompressLz4` / `DecompressLz4` + Catch2 testi geçti. | Faz 3 |
| **brotli** | **Mevcut (Bağlı)** | `DataFormatToolkit::CompressBrotli` / `DecompressBrotli` + Catch2 testi geçti. | Faz 3 |
| **LZMA SDK** | Planlanıyor | Paketleme / installer yüksek oranlı sıkıştırma. | Faz 3 |
| **7-Zip** | İsteğe bağlı | `.7z` arşiv içe aktarma (`LZMA SDK` ile büyük ölçüde kapsanır). | Faz 6 |
| **xxHash** | **Mevcut (Bağlı)** | `DataToolkit::Hash64` / `HashString64` (`XXH64`) + Catch2 testi geçti. | Faz 3 |
| **crc32** | **Mevcut (Bağlı)** | `UiCacheToolkit::ComputeCrc32` (`zlib` `crc32()`) + Catch2 testi geçti. | Faz 3 |
| **SHA-1** | **Mevcut (Bağlı)** | `DataToolkit::Sha1Hex` (`TinySHA1`) RFC 3174 Catch2 testi geçti. | Faz 3 |
| **cityhash** | İsteğe bağlı | `xxHash` ile çakışır. | Faz 6 |
| **SpookyHash** | İsteğe bağlı | `xxHash` ile çakışır. | Faz 6 |
| **smhasher** | İsteğe bağlı | Hash test/benchmark paketi (yalnızca test). | Faz 6 |
| **rapidjson** | **Mevcut (Bağlı)** | `DataToolkit::ValidateJson` / `GetJsonStringField` + Catch2 testi geçti. | Faz 3 |
| **TinyXML2** | **Mevcut (Bağlı)** | `DataToolkit::ValidateXml` + Catch2 testi geçti. | Faz 3 |
| **LibYAML** | **Mevcut (Bağlı)** | `DataFormatToolkit::ValidateYaml` + Catch2 testi geçti. | Faz 3 |
| **Protobuf** | Planlanıyor | İkili ağ mesajları / araç IPC / save şeması. | Faz 5 |
| **SQLite** | **Mevcut (Bağlı)** | `SqliteDb` (3.47.2 amalgamation, asset indeksi/metadata) + Catch2 testi geçti. | Faz 5 |
| **LMDB** | **Mevcut (Bağlı)** | `LmdbCache` (memory-mapped key/value DDC/shader cache) + Catch2 testi geçti. | Faz 5 |

---

## 6. Ağ ve Güvenlik

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **Asio** | **Mevcut (Bağlı)** | Standalone `asio` (`NetAudioToolkit::RunAsioPostCheck`) + Catch2 testi geçti. | Faz 5 |
| **OpenSSL** | Planlanıyor | TLS/HTTPS/kripto (Windows/Linux; Android'de dikkatli boyut). | Faz 5 |
| **mbed TLS** | **Mevcut (Bağlı)** | `CryptoToolkit` (v3.6.2 `mbedcrypto`, SHA-256 + Base64) + Catch2 testi geçti. | Faz 5 |
| **curl** | Planlanıyor | HTTP/HTTPS indirme, launcher/asset store/API istemcisi. | Faz 5 |
| **nghttp2** | Planlanıyor | HTTP/2 (`curl` bağımlılığı / destek). | Faz 5 |
| **easywsclient** | **Mevcut (Bağlı)** | `easywsclient_static` statik kütüphane olarak bağlandı. | Faz 5 |
| **webby** | İsteğe bağlı | Gömülü HTTP/WS (`Asio` + mevcut MCP ile değerlendirilecek). | Faz 6 |
| **VRPN** | İsteğe bağlı | VR/tracking cihaz protokolü (XR hedefi açıldığında). | Faz 6 |

---

## 7. Çalışma Zamanı (Runtime)

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **libatomic_ops** | **Mevcut (Bağlı)** | `atomic_ops_static` (`atomic_ops.c` + `atomic_ops_stack.c`) bağlandı. | Faz 5 |
| **Mono** | İsteğe bağlı | C# betikleme (mevcut birincil: **Lua 5.4.7**; deneysel: **Muss 0.5.0**). | Faz 6 |
| **Boehm GC** | İsteğe bağlı | C/C++ gömülü runtime GC seçeneği. | Faz 6 |
| **musl** | Platforma özel | Statik Linux `PiRuntime` dağıtımı için C kütüphanesi (Windows'ta kullanılmaz). | Faz 6 |
| **Node.js** | İsteğe bağlı | Araç/plugin/web-tooling runtime'ı (`PiRuntime`'a gömülmez, boyutu çok büyük). | Faz 6 |

---

## 8. Temel Araçlar ve Test

| Kütüphane | Durum | Kullanım Alanı / Not | Hedef Faz |
|---|---|---|---|
| **Catch2** | **Mevcut (Bağlı)** | `PiUnitTests.exe` (28 test case, 466 assertion PASS; 44/44 `EngineSelfTest` dahil). | Faz 1 |
| **UnitTest++** | İsteğe bağlı | `Catch2` ile çakışır. | Faz 6 |
| **oneTBB** | Planlanıyor | Görev paralelliği / iş zamanlayıcı (OpenUSD zaten `tbb.lib` kullanıyor). | Faz 5 |
| **TLSF** | **Mevcut (Bağlı)** | `TlsfPool` O(1) bellek havuzu + Catch2 testi geçti. | Faz 5 |
| **sparsehash** | İndirildi (Include yolu eklendi) | `ThirdParty/sparsehash/src` include yolunda (`dense_hash_map`). | Faz 5 |
| **RE2** | Planlanıyor | Güvenli, doğrusal zamanlı regex (arama / linter). | Faz 5 |
| **tiny-regex-c** | **Mevcut (Bağlı)** | `MiniRegex::Match` + Catch2 testi geçti. | Faz 5 |
| **utfcpp** | **Mevcut (Bağlı)** | `DataToolkit::IsValidUtf8` / `Utf8CodepointCount` + Catch2 testi geçti. | Faz 3 |
| **snprintf** | **Mevcut (Bağlı)** | `pi_snprintf` (`ThirdParty/snprintf/snprintf.c`) taşınabilir C formatlayıcı bağlandı. | Faz 3 |
| **udis86** | İsteğe bağlı | x86/x64 disassembly (crash handler / profiler tanı). | Faz 6 |
| **plcrashreporter** | Platforma özel | macOS/iOS crash raporu (Windows'ta `PiCrashHandler.exe` aktif). | Faz 6 |
| **Boost** | İsteğe bağlı | Çok büyük bağımlılık; yalnızca gereken header-only modüller. | Faz 6 |

---

## Faz Bazlı Uygulama Sırası

### Faz 1 — Shader, Geometri ve Test Çekirdeği *(İlk Uygulanacak)*
- `glslang` + `SPIRV-Cross` + `smol-v` + `Vulkan-Headers`
- `meshoptimizer` + `mikktspace`
- `Catch2` (43 mevcut `EngineSelfTest` testini de koruyarak)

### Faz 2 — Doku Sıkıştırma, Işıklandırma ve UV
- `DirectXTex`, `bc7e`, `astc-encoder`, `etcpak`, `ISPCTextureCompressor`
- `tinyexr`, `CubeMapGen`, `ltc_code`, `Sobol`
- `xatlas`, `RectangleBinPack`, `renderdoc`

### Faz 3 — Veri, Sıkıştırma, Serileştirme ve Metin/UI
- `lz4`, `brotli`, `LZMA SDK`, `xxHash`, `crc32`, `SHA-1`
- `rapidjson`, `TinyXML2`, `LibYAML`, `double-conversion`, `utfcpp`, `snprintf`
- `HarfBuzz`, `ICU`, `emoji-segmenter`, `yoga-layout`

### Faz 4 — Görsel, Ses, Video, 2D ve Navigasyon
- `stb`, `libjpeg-turbo`, `libogg`, `libvorbis`, `LAME`, `libvpx`, `libwebm`
- `recastnavigation`, `Box2D`, `clipper`, `libtess2`, `voronoi`, `Particle Trimmer`

### Faz 5 — Ağ, Güvenlik, Veritabanı ve Altyapı
- `Asio`, `curl`, `nghttp2`, `OpenSSL` (masaüstü), `mbed TLS` (mobil), `easywsclient`
- `Protobuf`, `SQLite`, `LMDB`
- `oneTBB`, `TLSF`, `sparsehash`, `RE2`, `tiny-regex-c`, `libatomic_ops`

### Faz 6 — İleri Ray Tracing, WebGPU, Alternatifler ve Runtime Seçenekleri
- `OpenImageDenoise`, `embree`, `RadeonRays`, `dawn/tint`
- Alternatif/isteğe bağlı: `ETCPACK`, `etc2comp`, `Crunch`, `HLSLcc`, `MojoShader`, `jpeg-compressor`, `FreeImage`, `libtheora`, `7-Zip`, `cityhash`, `SpookyHash`, `smhasher`, `webby`, `VRPN`, `GKlib`/`METIS`, `RadixRedux`, `Creating efficient triangle strips`, `erich666/jgt-code`, `UnitTest++`, `udis86`, `Boost`
- Platforma özel / ağır runtime: `Mono`, `Boehm GC`, `musl`, `Node.js`, `plcrashreporter`

---

## Lisans ve Dağıtım Kuralları
- Her yeni kütüphane `ThirdParty/` altına eklendiğinde lisansı **`THIRD_PARTY_NOTICES.txt`** dosyasına otomatik/eksiksiz eklenir.
- Copyleft/kısıtlı lisanslı paketler (`LAME`, `FreeImage`, `7-Zip` / `GPL`/`LGPL` bileşenleri) **dinamik bağlantı veya isteğe bağlı modül** olarak ayrı değerlendirilir.
- Fizik kuralı değişmez: **3D fizik %100 NVIDIA PhysX 5.13.0** (`Box2D` yalnızca 2D Paper2D içindir).
