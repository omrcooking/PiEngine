# Pi Engine — tasarım eleştirisi ve rota

Sürüm: **2026.1.0f7** (`fc37914`). Tarih: 2027-01-01.
Bu dosya özellik listesi değildir. Motorun kendini anlattığı hikâye ile kodun taşıyabildiği ürün arasındaki farktır.

> **Güncelleme (`v2027.1.0f3`):**
> - **A — Yalanı kes:** Tamamlandı (`readme.txt`, `r.ssr` → `r.planarMix`, dürüst Export/MCP etiketleri, self-test sayısı güncel `36/36`).
> - **B — Tek `World::Tick`:** Tamamlandı (`Source/Core/World.hpp/.cpp`, `MainWindow` ve `Runtime/main.cpp` tek döngüye bağlandı, `WorldTickDeterminism` #35 300-frame hash testi eklendi).
> - **C — Chunk'lı `.piscene` v18:** Tamamlandı (`v1..v17` donduruldu, `LGHT`/`PHYS`/`ENTT`/`END!` chunk formatı ve bilinmeyen chunk atlama eklendi, `SceneSerializerV18Chunked` #36 testi geçti).
> - **D — Shader ayrıştırma & backend menü temizliği:** `DX12Shaders.hpp` 10 bağımsız `.hlsl` dosyasına bölündü (`Source/Shaders/DX12/*.hlsl` + `cmake/EmbedDX12Shaders.cmake`); OpenGL ve Windows-Metal stub menüden çıkarıldı.
> - **E — Aktif tür seçimi:** Varsayılan dürüst hedef **E1 (PC diorama / araç / mimari araç)** olarak kayda geçti (E2 skinned mesh açıkça seçilene kadar iskelet/morph/GAS eklenmez).

## Hüküm

Pi Engine bir oyun motoru değil. **Windows’ta çalışan, Qt6’ya yapışmış, DirectX 12’ye yazılmış bir diorama editörü** ve onun yanında duran gerçek bir Win32 oyuncusu. Geri kalanı — beş grafik backend’i, dört export platformu, UE4 parite tablosu — vitrin.

Vitrin pahalıya patladı. Her yeni “faz” sahneye bir alan, serializer’a bir `if (version >= N)`, editöre bir slot, Lua’ya bir fonksiyon, MCP’ye bir araç ekledi. Omurga eklemedi. 2026.1.0f7’de hâlâ **dünyayı tick eden bir `World` yok**. Oyun döngüsü iki yerde elle yazılmış: `Source/Editor/MainWindow.cpp` (~8800 satır) ve `Source/Runtime/main.cpp` (~910 satır). Linux/macOS girişi (`Source/Runtime/main_posix.cpp`, 86 satır) paketi mount edip `Ready` basıp `return 0` yapıyor. Android (`Platform/Android/.../PiAndroidMain.cpp`) `PiCore` çağırmaz; sahnenin fotoğrafını GLES3 ile çizer. Export diyaloğu buna rağmen `windows|android|linux|macos` der.

Kendine UE4 paritesi diye bakan bir kod tabanı, karakter oynatamaz. Kapsül kontrolcü var, yürüme döngüsü yok. İskelet, skin, morph, anim graph — `Source` içinde yok. Buna “animasyon sistemi” denmiş; olan şey transform/renk/ışık tween’i (`.pianim`).

Aşağısı nezaket payı bırakmadan, dosya dosya.

---

## 1. Ürün yalanı

`ROADMAP_UE4_PARITY.md` işaret kutusu koleksiyonu. Kutular gerçek kodu tarif ediyor; sorun kutuların bir motor ettiği iddiası.

- `readme.txt` hâlâ **Jolt Physics v5.7.0** ve **`.piscene` v5** diyor. Kod PhysX 5.13 ve sahne **v17**. Üçüncü parti listesi de Jolt. Projeyi açan ilk dosya yalan.
- Proje dosyalarındaki `"engineVersion": "0.1.0"` motorun `2026.1.0f7`’si ile alakasız. Üç sürüm hikâyesi bir arada: Unity-tarzı motor sürümü, piproj içi 0.1.0, launcher crate 0.1.0.
- Yol haritası “32/32 self-test” diyor. `EngineSelfTest.cpp` **34** kayıt tutuyor. Testler pencere açmaz, kare çizmez, aracı N frame sürmez, backend görüntülerini karşılaştırmaz. Yeşil test, POSIX’in çıkmasıyla aynı repoda durabiliyor. Bu testler serializer ve oyuncak fonksiyonları koruyor; ürünü korumuyor.
- `r.ssr` ekran uzayı yansıması değil. Yol haritası bunu dipnotta itiraf ediyor, menüde hâlâ SSR diye duruyor. İsimlendirme borçtur: bir yıl sonra kimse dipnotu okumaz.
- “Çapraz platform export” paket kopyalamaktır. Oynanabilir sözleşme tek platformda tutuluyor.

Dürüst cümle şu olmalı ve export UI’ında yazmalı: **oynanabilir hedef Windows’tur. Android bir görüntü önizlemesidir. Linux ve macOS henüz oyuncu değildir.**

## 2. Oyun döngüsü diye bir nesne yok

Bir motorun ilk tipi şudur: sahne, zaman, fizik, script, ses, AI, ağ. Bunları tek `Tick(dt)` sahibi. Pi’de bu sahip editör penceresi.

`MainWindow.hpp` Animator, AsyncTaskQueue, AiSystem, AudioEngine, EnhancedInput, IRenderer, InputSystem, Logger, NavGrid, NetDriver, PhysicsWorld, SaveGame, Scene, ScriptEngine, Spline, TerrainSculptor, TimeOfDay hepsini include ediyor. Play/pause/stop, undo, inspector, MCP dispatch, arazi fırçası, film — aynı sınıf. `OnFrameStepped` editörün oyunudur.

Sonuçlar:

- POSIX oyuncusu boş çünkü kopyalanacak bir çekirdek yok. Windows `main.cpp` Win32, DWM, loading screen ve `DX12Renderer.hpp` include’u ile örülmüş. “Multi-backend” diye geçen dosya DX12 header’ına doğrudan bağlı.
- Editörde Play ile paketlenmiş exe iki ayrı döngü. Birini düzeltince diğeri eski kalır. f5/f6/f7 bugfix commit’leri bu yüzden bitmez; her seferinde iki kopyayı ve viewport’u ayrı yamamak gerekir.
- Yeni platform “bir main daha” demektir. Bu, platform sayısını özellik sanan bir tasarım.

`PakVfs::Instance()` gibi süreç geneli duruma da aynı hastalık bulaşmış. İki paketi aynı anda mount etmek, testi izole etmek, oyunu unload etmek tasarlanmamış.

## 3. Entity bir bileşen sistemi değil, her şeyi taşıyan bir çuval

```478:503:Source/Core/Scene.hpp
struct Entity {
    uint32_t id = 0;
    uint32_t parentId = 0;
    std::string name;
    std::string tag;
    bool visible = true;
    PrimitiveType primitive = PrimitiveType::Cube;
    std::string meshPath;
    TransformComponent transform;
    MaterialComponent material;
    PhysicsComponent physics;
    VehicleComponent vehicle;
    CharacterComponent character;
    SoftBodyComponent softBody;
    ConstraintComponent constraint;
    CameraComponent camera;
    LightComponent light;
    AudioComponent audio;
    ScriptComponent script;
    ParciEmitterComponent parci;
    AnimationComponent animation;
    SplineComponent spline;
    UiElementComponent ui;
    AiComponent ai;
    SpriteComponent sprite;
};
```

Her küp bir araç, bir ragdoll adayı, bir AI, bir HUD elemanı ve bir sprite’tır; alanlar varsayılanla “kapalı” durur. Bu ECS değildir. Bu, özellik eklemenin en hızlı ve en ölümcül yoludur.

Bedeli:

- Kopya, undo snapshot (`SceneSnapshot` bütün `vector<Entity>`), ağ replikasyonu ve save, kullanılmayan alanları da taşır. “Net” tag’i ile transform yollamak, bu struct büyüdükçe ya her şeyi yollar ya da elle alan seçersin. İkisi de replication graph değildir; ikisi de şimdiden wrong default.
- Yeni sistem = `Scene.hpp` + serializer dalı + inspector slot’u + Lua binding + MCP aracı. Beş dokunuş, sıfır modül sınırı. 17 bileşenlik struct’a iskelet eklemek bu dosyayı ve v17’yi çökertir.
- `tag == "Net"` bir ağ mimarisi değil, string ile dalga geçmektir. Authority, ilgi alanı, sahiplik, spawn protokolü yok. `127.0.0.1` loopback testi bu tasarımı doğrulamaz; yalnızca soketin açık olduğunu doğrular.

## 4. Sahne formatı bir şema değil, 17 katlı if merdiveni

`SceneSerializer.cpp` `kSceneVersionV1` … `kSceneVersionV17` tutuyor ve her alanı `if (version >= kSceneVersionVn)` ile okuyor. v1’i okumak, on yedi özelliğin tarihini runtime’da yaşatmak demek. Bu, “geriye uyum” diye satılan bir bakım tuzağı.

Şema yok: alan adı yok, chunk yok, bilinmeyen bloğu atlama yok. v18 iskelet, v19 morph, v20 streaming alt seviyesi — her biri bu fonksiyona bir dal daha. Bir noktada eski sahne açılmaz, çünkü kimse v3’ün hangi bayrakla yazıldığını hatırlamaz. Testler de her sürümü değil, mutlu yolu yoklar.

Doğru kırılma: **v17’yi son append-only sürüm ilan et.** Sonraki format bir içindekiler tablosu (chunk tipi, bayt uzunluğu, atlanabilir bilinmeyen chunk) olsun. Eski okuyucu kalır, yeni yazıcı bir kez dönüştürür.

## 5. `IRenderer` bir soyutlama değil, DX12’nin dilek listesi

`Source/Core/IRenderer.hpp` DLSS, gizmo, HUD komutları, parçacık, loading screen, editör view mode ve sahne tipi biliyor. Varsayılan metotlar `return false` ve `"Split init not supported on this backend."`

Gerçek çizim:

| Backend | Boyut (boşluksuz satır) | Ne çizer |
|---|---:|---|
| DX12 | `DX12Renderer.cpp` 4912 + `DX12Shaders.hpp` 1502 | Ürün: PBR, su, gölge, SSAO, god ray, bloom, ACES, bulut, parçacık, çimen, MSAA, DLSS |
| DX11 | 1161 | Kısaltılmış PBR |
| Vulkan | 1344 | Albedo, metal/rough, en fazla 8 ışık, gökyüzü, çizgi. Gölge haritası, normal, SSS yok |
| OpenGL | 899 | Windows WGL. Diğer OS’ta tek cümlelik ret |
| Metal | Windows’ta stub | Bu makinede çalışmaz |
| GLES3 Android | ayrı program | Önizleme. Oyun değil |

Viewport sınıfının adı `DX12ViewportWindow`. Menüden backend değiştirmek, beş eşit motor vermez. Shader’ın 1500 satırlık bir C++ header’da yaşaması da ayrı bir tasarım borcu: derleme bir shader değişince şişer, backend’ler shader’ı paylaşamaz, Vulkan GLSL’i başka bir klasörde fakir akrabadır.

Beş backend’i “Phase 20 tamam” diye işaretlemek, hiçbiri için bir **kare sözleşmesi** yazmamaktır. Sözleşme olsaydı Vulkan’da gölge yokken menü “Vulkan” diyemezdi; “Vulkan (lit mesh only)” derdi.

## 6. Fizik bir arayüz değil, bir `#if`

`PhysicsWorld.cpp` ~1687 satır, `PI_HAS_PHYSX` ile ikiye bölünmüş. Bayrak yoksa her çağrı `"NVIDIA PhysX SDK is not built on this target."` der. Araç, kumaş, 8 joint, ragdoll, buoyancy bu dosyanın içinde ve `Entity` üzerindeki PhysX şekilli struct’larda.

`ThirdParty/JoltPhysics` duruyor, linklenmiyor. Geçiş cesedi temizlik sayılmamış. Mobilde Jolt’a dönmek artık “başka bir backend” değil; gameplay tiplerini PhysX’ten sökmek demek. O iş yapılmadan Android’e fizik hayaldir.

Ayrıca triangle mesh dinamik gövdede convex’e düşer. Bu tür sessiz fallback’ler araç ve ragdoll bug’larının kaynağı olur; log’a bir satır, editörde bir rozet yoksa kullanıcı “motor bozuk” der, haklıdır.

## 7. İçerik modeli yol, string ve ikinci bir pipeline

Bileşenler dosya yolu tutar (`meshPath`, doku yolu, script yolu). GUID yok, bağımlılık grafı yok, cook’un tek çıktısı yok. Windows `game.pak` içine sahneyi koyar. Android aynı sahneyi çalıştıramadığı için `.pimesh` / `.pitex` / `startup_scene.txt` diye **ikinci bir gerçek** üretir. İki gerçek, bir hafta içinde ayrışır. f5–f7 viewport bug’ları bunun editör tarafındaki kardeşidir: child entity’nin dünya transformu bir yerde unutulur, çünkü transformun tek sahibi yoktur, her araç kendi çarpımını yazar.

Import yüzeyi (OBJ, glTF, FBX, Draco, Alembic, USD, ZIP, Unreal `.uasset` yoklama) bir pipeline değildir. Pipeline, içeri giren her şeyin aynı runtime mesh’e, aynı materyal asset’ine, aynı koordinat sistemine indiği yerdir. Şu an her format kendi if’ine iniyor; “RH→LH” notu arazide var, her importer’da bir sözleşme olarak yok.

## 8. Script üç kapı, gameplay sıfır çerçeve

Lua 5.4.7 (`ScriptEngine.cpp` ~2400 satır), blueprint’in Lua’ya derlenmesi, Muss 0.5 Rust FFI. Üç ön uç, bir yaşam döngüsü: `on_start` / `on_update`. Bu bir oyun yazmak için yeter, bir motorun gameplay katmanı olmak için yetmez.

Eksik olan GAS değildir. GAS, bu struct’un üstüne konacak bir etiket daha olur. Eksik olan:

- Sahip olunan bir aktör yaşamı (spawn, destroy, enable) script ile fizik ile ağın aynı fonksiyondan geçmesi.
- Tek bir input yolu. `InputSystem` ve `EnhancedInput` yan yana. İkisi de “gerçek”. Oyun hangi biri olduğunu bilmemeli.
- Oyun modu / pawn / player controller ayrımı yok. Kamera, karakter ve script entity alanları. Bir FPS, bir araç, bir strateji aynı çuvala yazılır; kurallar `MainWindow` içindeki özel koda kaçar.

Üç script dili bir vizyon değil, kararsızlıktır. Birini birincil ilan etmeden (Lua) diğer ikisi demo olarak kalmalı. Muss FFI ve blueprint derleyicisi bozulursa oyun hâlâ Lua ile açılmalı. Şu an üçünün de “tamam” görünmesi, üçünü birden sürdürmek zorunda bırakır.

## 9. Animasyon, AI, UI, ses — her biri bir demo derinliğinde ve hepsi çekirdeğe gömülü

Bunlar kötü fikirler değil. Kötü olan, demo derinliğinde olup çekirdek tipe kaynak olmuş olmaları.

- **Animasyon.** Tween ve Catmull-Rom kamera. Karakter kontrolcü bir kapsülü yürütür, mesh o yürüyüşü bilmez. Araç lastiği döner, tekerlek kemiği yoktur. Bu motorla üçüncü şahıs oyun çıkmaz. Bunu kabul etmeden “UE4 anim paritesi”ne madde eklemek kendini kandırmaktır.
- **AI.** Görüş konisi, duyma yarıçapı, kısa behavior tree, grid A*. Navmesh yok, ajan yok, EQS yok. `'` debug çizgisi, sistemin ürünleştiğini göstermez. Düşman bir entity’dir; kapı, örtü, grup diye bir şey yoktur.
- **UI.** Dört primitive: Panel, Label, ProgressBar, Crosshair. Bunlar renderer’ın `HudDrawCmd` listesine gider. Oyun arayüzü büyüdükçe `IRenderer` büyür. Layout, focus, dokunma, atlas, çözünürlük bağımsızlığı yok. Android’de bu HUD zaten çalışmıyor, çünkü script çalışmıyor.
- **Ses.** miniaudio, 3 bus, bir LPF, bir Schroeder reverb. Oyun için kullanılabilir. Ses tasarımı aracı değil. Sorun bu değil; sorun sesin de `MainWindow` ve Windows player döngüsüne elle bağlanması. `World::Tick` olmayınca her yeni bus yine iki main’e yazılır.
- **Ağ.** Non-blocking UDP, transform replikasyonu, üç RPC süsü. Oturum, sahip, tahmin, geri sarma, ilgi yönetimi yok. Bunu “ağ ve çok oyunculu” diye faz tamam saymak, sonraki yılın bütün netcode’unu bu soketin üstüne sıvamaya davetiye çıkarır. Sıvanmaz. Baştan yazılır. Şimdi itiraf etmek daha ucuz.

## 10. Editör bir kabuk değil, ürünün tamamı

Qt6 seçimi Windows editörü için meşru. Meşru olmayan, editörün motorun modül sınırı olması.

- MCP (`http://127.0.0.1:17788/mcp`, onlarca `pi_*` aracı) `MainWindow::DispatchMcpTool` üstünden gidiyor. Uzaktan kumanda, dünya API’sinden geniş. Otomasyon, editörün private slot’larını sözleşme sanıyor. Yarın `OnPhysicsChanged` bölününce bütün araçlar kırılır.
- Undo, entity vektörünün fotoğrafı. Bileşen bazlı, işlem bazlı bir history yok. Sahne büyüyünce her fırça darbesi dünyayı kopyalar. Arazi sculpt bununla yaşayamaz; ya kopyayı keser ya da kare düşer. İkisi de şu tasarımın faturası.
- Tek pencere ~8800 satır. İnceleme yapılamaz, sahip bulunamaz, çakışma çözülmez. f7 “full-engine bug audit” commit’i bu yüzden bir mimari olay değil, bir temizlik turu. Tur biter, sınıf durur.

## 11. Bilerek yapılmayanlar (ve yapılmış gibi duranlar)

Yol haritasının `[ ]` ve `[-]` listesi doğru şeyleri ertelemiş: streaming, sanal doku, kırılma, DoF, HDR çıkış, destruction, GAS, Python, yansıma, DXR, groom. Bunları şimdi yazmak suçtur. Suç, bunların yokluğunu değil, **onlarsız da “UE paritesi” diye bir belge tutmayı** normalleştirmek.

Ayrıca donanım bahanesiyle kapatılamayacak boşluklar:

- Level streaming yok çünkü sahne bellekte tek blob. Chunk formatı yokken streaming yazılmaz.
- Skeletal mesh yok. Bu bir “ileri faz” değil, tür seçimi. Seçim yapılmamış.
- Fizik ve ses Windows şekilli. Diğer hedefler stub.
- Render target / RTT API yok. Kamera-içi kamera, güvenlik kamerası, su kırılması, editör material preview’un kendisi bile ayrı widget hack’ine mahkûm. `MaterialPreviewWidget` var; oyun bunu kullanamaz.

---

## Ne dürüstçe iyi

Eleştiri işe yarasın diye: Windows DX12 yolu gerçekten çiziyor. PBR, gökyüzü, gölge, post, arazi sculpt, PhysX araç/karakter, Lua, şifreli paketli `PiRuntime.exe`, crash handler, shader cache. Bu, bir kişinin (veya küçük bir ekibin) çıkardığı ciddi bir teknik demo ve kullanılabilir bir PC sandbox’ı. Sorun yetenek değil. Sorun her demonstrasyonun çekirdek tipe promov edilmesi ve vitrin ile ürünün aynı ada sahip olması.

Bunu koru. Üstüne UE listesi ekleme.

---

## Rota

Kural: **yeni UE kutusu yok**, ta ki aşağıdaki A–C bitene kadar. Menüye madde eklemek yasak. Mevcut stub’lar ya çalışır ya da adını kaybeder.

### A — Yalanı kes (günler, hafta değil)

1. `readme.txt` PhysX 5.13 ve sahne v17 diye düzeltilecek. Jolt “artık kullanılmıyor” diye tek satır, ya da third party’den çıkarılacak. Duruyorsa linklenmeyen kod ölü koddur.
2. Export diyaloğu ve MCP `pi_export_game`: Linux/macOS “paket iskeleti, oyun döngüsü yok”, Android “GLES önizleme, script/fizik/ses yok”. Buton bu cümleyi gizlemeyecek.
3. `r.ssr` adı `r.planarMix` olacak, ya da gerçek SSR yazılana kadar konsol yardımı dipnotu değil, adı doğrusunu söyleyecek.
4. Self-test sayısını yol haritasıyla eşle. Yeni test ancak bir kullanıcı sözleşmesini kilitliyorsa eklenecek (aşağıda D).

### B — Tek `World::Tick` (bu motorun gerçek Phase 23’ü)

Yeni tip, editörden ve Win32’den bağımsız:

- Sahip oldukları: `Scene`, sabit adım fizik, script, animasyon tween, ses, AI, nav sorgusu, net poll, input örnekleme, zaman.
- `Tick(dt)`, `StartPlay`, `StopPlay` (editör snapshot’ına döner), `LoadScene`, `SaveScene`.
- `MainWindow::OnFrameStepped` ve `Runtime/main.cpp` döngüsü bu çağrıya iner. İkinci kopya kalmaz.
- POSIX `main`, aynı `Tick` ile bir pencere açana kadar export listesinden çıkar. “Ready basıp çıkmak” bir platform sayılmaz.
- `PakVfs` süreç singleton’ı olmaktan çıkar; `World` veya runtime onu sahip olarak tutar.

Bu bitmeden Android’e fizik taşımak, yeni backend eklemek ve GAS konuşmak yasak. Taşınacak bir dünya yok.

### C — Veri modeli kırılması (v17’den sonra bir kez)

1. **v17 dondurulur.** Okuyucu kalır. Yazıcı v18 yazar.
2. v18 chunk’lıdır: bilinmeyen chunk atlanır, her bileşen kendi chunk’ıdır. Entity, “üzerinde hangi chunk var” listesidir. Boş `VehicleComponent` her küpte taşınmaz.
3. Asset referansı yol string’i olmaktan çıkar: proje içi id, yol ise id’nin bir görüntüsü. Cook, id → paketlenmiş blob. Android dahil her hedef aynı blob’u okur. `.pimesh` yan yolu ya bu cook’un bir çıktısı olur ya da silinir; ikinci bir sahne dili olmaz.
4. Undo, tüm entity vektörünün kopyası olmaktan çıkar. İşlem kaydı (transform değişti, bileşen eklendi, arazi bölgesi değişti). Arazi için bölge; dünya için değil.

İskelet ancak bu adımdan sonra eklenir. v17 merdivenine kemik dizisi gömülmez.

### D — Bir çizim sözleşmesi, beş menü maddesi değil

1. Shipping RHI: **DX12**. İkinci RHI en fazla bir tane: **Vulkan**, ve yalnızca sözleşmedeki maddeler bitince menüde “Vulkan” yazar.
2. Sözleşme, kare başına ölçülür: opak PBR mesh, normal+roughness+AO, bir directional shadow, gökyüzü, tonemap, seçim çizgisi. Parçacık, çimen, DLSS, su, god ray bu sözleşmenin dışında kalır; DX12 özelliği olarak etiketlenir, `IRenderer` saf sanalı olmaz.
3. `IRenderer` ikiye ayrılır. Oyun çizimi: sahne + kamera + view mode. Editör örtüsü: gizmo, grid, ikon. HUD: renderer’ın text bilmesi değil, ayrı bir 2D liste tüketicisi. Bugün `HudDrawCmd` zaten yarı yolda; sahibi renderer olmaktan çıkmalı.
4. `DX12Shaders.hpp` header-içi dev shader olmaktan çıkar. Derleme birimi shader dosyasıdır. Backend eşitliği iddiası, aynı sahnenin iki backend’de istatistik ve (mümkünse) görüntü farkıyla bir teste kilitlenmeden menüye yazılmaz.
5. OpenGL ve Windows-Metal stub menüden iner. Kod durabilir. Ürün yalanı duramaz. DX11, “DX12 olmayan Windows yedeği” diye tek cümleyle kalır; feature kovalamaz.

### E — Tür seçimi (kaçınılan karar)

İki yoldan biri. İkisi birden “ileri faz” diye bırakılamaz.

**E1 — PC diorama / araç / mimari araç.** Üçüncü şahıs karakter yok, bu belgede ve editörde yazılır. Karakter bileşeni “kapsül + kamera” diye yeniden adlandırılır. Animasyon tween olarak kalır. Yol haritasındaki skeletal / Control Rig / GAS silinir. İş: B + C + D, sonra arazi, ışık, USD, film. Bu, bugünkü kodun dürüst ürünüdür ve bitirilebilir.

**E2 — Oyun motoru.** O zaman sonraki altı ayın tek büyük işi skinned mesh’tir: iskelet, 4-kemik ağırlık, clip, play mode’da kapsülle aynı aktörde mesh. Morph, control rig, GAS, replication graph bu işten sonradır. Sırayı bozmak, yine kutu koleksiyonuna dönmektir.

Bu dosya E1’i önerir, ta ki E2 açıkça seçilene kadar. Seçilmemiş E2, A–D’yi yiyen bir hayalettir.

### F — Ancak ondan sonra

Sıra bağımlıdır, istek listesi değildir:

1. Play ile exe’nin aynı `World` testi: aynı sahne, 300 frame, transform hash’i aynı. Bu test yoksa “bug audit” turu yine tiyatro olur.
2. Android ya `World::Tick` + bir RHI (GLES veya Vulkan) ile aynı sahneyi **simüle** eder, ya da export’tan “önizleme” olarak ayrı kalır. İkisi aynı buton olamaz.
3. Ağ, bugünkü UDP sürücünün üstüne yama değil. `World` içindeki spawn/destroy’tan doğan bir protokol. E1 seçilirse ağ “diorama izleyici” olarak küçülür ve bu da meşrudur.
4. Streaming, chunk’lı v18 oturmadan yazılmaz.
5. GAS, iskelet ve birincil script dili oturmadan yazılmaz.

---

## Bilerek yapılmayacaklar

- Altıncı grafik API.
- Menüde yeni bir “UE5.x” maddesi (DoF, LUT, virtual texture, HDR) A–D bitmeden.
- Üçüncü script dili, ya da Muss’u Lua ile eşit tutmaya devam etmek.
- Jolt’u PhysX’in yanına “seçenek” diye bağlamak. İkinci fizik, ancak `PhysicsWorld` bir arayüz olduktan ve Entity PhysX tiplerinden arındıktan sonra.
- MCP aracını dünya fonksiyonundan önce eklemek. Araç, `World` veya cook API’sinin ince bir sargısıysa vardır.
- `MainWindow.cpp`’ye yeni oyun kuralı. Sığmaz. Sığdığı her sefer B bozulur.

## Bitti saymanın ölçüsü

A–D bittiğinde repoda şunlar doğrulanabilir olmalı:

- `readme.txt` ile `EngineVersion.hpp` ile serializer aynı motoru anlatıyor.
- Grep ile ikinci bir simülasyon döngüsü bulunmuyor; bulunan tek şey `World::Tick`.
- Export UI, oynayamayan hedefe “oyna” demiyor.
- Yeni bir bileşen eklemek `Entity` struct’ına alan eklemek değil, chunk kaydetmek.
- Vulkan menüdeyse, sözleşmedeki sahne DX12 ile aynı testi geçiyor. Değilse menüde yok.
- Bir sahne Windows player’da 300 frame tick oluyor ve aynı hash editör Play’inde de çıkıyor.
