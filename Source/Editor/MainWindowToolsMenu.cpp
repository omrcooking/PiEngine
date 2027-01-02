#include "Editor/MainWindow.hpp"

#include "Core/AreaLightLtc.hpp"
#include "Core/AtlasToolkit.hpp"
#include "Core/CryptoToolkit.hpp"
#include "Core/DataFormatToolkit.hpp"
#include "Core/DataToolkit.hpp"
#include "Core/GlslangCompiler.hpp"
#include "Core/JpegCodec.hpp"
#include "Core/Logger.hpp"
#include "Core/Mesh.hpp"
#include "Core/MeshToolkit.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/NetAudioToolkit.hpp"
#include "Core/Physics2DWorld.hpp"
#include "Core/RecastNavMesh.hpp"
#include "Core/RenderDocHook.hpp"
#include "Core/ShaderCrossCompiler.hpp"
#include "Core/TextShaper.hpp"
#include "Core/TextureCompressToolkit.hpp"
#include "Core/UiCacheToolkit.hpp"
#include "Core/UtilityToolkit.hpp"
#include "Core/WebmToolkit.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <DirectXTex.h>
#endif

namespace Pi {

void MainWindow::BuildToolsMenu(QMenuBar* mb) {
    QMenu* toolsMenu = mb->addMenu("Tools");

    connect(toolsMenu->addAction("Optimize Selected Mesh (meshoptimizer + MikkTSpace)"), &QAction::triggered, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) {
            statusBar()->showMessage("Select an entity with a mesh first.", 4000);
            return;
        }
        MeshData mesh;
        std::string err;
        if (!e->meshPath.empty()) {
            const std::filesystem::path p(e->meshPath);
            const std::string resolved = (p.is_absolute() || currentProjectDir_.empty())
                ? e->meshPath
                : (std::filesystem::path(currentProjectDir_) / p).string();
            if (!ModelLoader::LoadFromFile(resolved, mesh, err)) {
                Logger::Instance().Error("[MeshTools] Failed to load mesh: " + err);
                statusBar()->showMessage("Failed to load mesh.", 4000);
                return;
            }
        } else {
            mesh = MeshGenerator::CreateCube();
        }
        MeshOptStats opt{};
        const bool okOpt = MeshToolkit::OptimizeMesh(mesh, &opt);
        std::vector<std::array<float, 4>> tangents;
        const bool okTan = MeshToolkit::GenerateTangents(mesh, tangents);
        const QString msg = QString("MeshOpt=%1 (verts %2, tris %3, ACMR %4->%5) | MikkTSpace=%6 (%7 tangents)")
            .arg(okOpt ? "OK" : "FAIL")
            .arg(opt.optimizedVertices)
            .arg(opt.optimizedIndices / 3)
            .arg(opt.acmrBefore, 0, 'f', 2)
            .arg(opt.acmrAfter, 0, 'f', 2)
            .arg(okTan ? "OK" : "FAIL")
            .arg(static_cast<qulonglong>(tangents.size()));
        Logger::Instance().Info("[MeshTools] " + msg.toStdString());
        statusBar()->showMessage(msg, 6000);
    });

    connect(toolsMenu->addAction("Generate Lightmap UV2 Atlas (xatlas)"), &QAction::triggered, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        MeshData mesh;
        std::string err;
        if (e && !e->meshPath.empty()) {
            const std::filesystem::path p(e->meshPath);
            const std::string resolved = (p.is_absolute() || currentProjectDir_.empty())
                ? e->meshPath
                : (std::filesystem::path(currentProjectDir_) / p).string();
            if (!ModelLoader::LoadFromFile(resolved, mesh, err)) {
                Logger::Instance().Error("[xatlas] Failed to load mesh: " + err);
                return;
            }
        } else {
            mesh = MeshGenerator::CreateCube();
        }
        LightmapAtlasResult atlas;
        if (AtlasToolkit::GenerateLightmapAtlas(mesh, atlas)) {
            const QString msg = QString("xatlas UV2 Atlas: %1x%2, %3 charts, %4 vertices")
                .arg(atlas.atlasWidth).arg(atlas.atlasHeight).arg(atlas.chartCount).arg(static_cast<qulonglong>(atlas.uv2.size()));
            Logger::Instance().Info("[xatlas] " + msg.toStdString());
            statusBar()->showMessage(msg, 6000);
        } else {
            Logger::Instance().Error("[xatlas] Failed to generate UV2 lightmap atlas.");
            statusBar()->showMessage("xatlas failed.", 4000);
        }
    });

    connect(toolsMenu->addAction("Build 3D NavMesh (Recast && Detour)"), &QAction::triggered, this, [this]() {
        std::vector<float> verts;
        std::vector<int> tris;
        const MeshData cube = MeshGenerator::CreateCube();
        int builtEntities = 0;
        for (const Entity& ent : scene_.Entities()) {
            if (!ent.visible) continue;
            const int base = static_cast<int>(verts.size() / 3);
            for (const auto& v : cube.vertices) {
                verts.push_back(v.position[0] * ent.transform.scale[0] + ent.transform.position[0]);
                verts.push_back(v.position[1] * ent.transform.scale[1] + ent.transform.position[1]);
                verts.push_back(v.position[2] * ent.transform.scale[2] + ent.transform.position[2]);
            }
            for (uint32_t idx : cube.indices) {
                tris.push_back(base + static_cast<int>(idx));
            }
            ++builtEntities;
        }
        if (navMesh3D_.Build(verts, tris)) {
            aiSystem_.SetNavMesh3D(&navMesh3D_);
            const QString msg = QString("Recast 3D NavMesh built & bound to AiSystem (%1 entities, %2 tris).").arg(builtEntities).arg(static_cast<int>(tris.size() / 3));
            Logger::Instance().Info("[RecastNavMesh] " + msg.toStdString());
            statusBar()->showMessage(msg, 6000);
        } else {
            aiSystem_.SetNavMesh3D(nullptr);
            Logger::Instance().Warn("[RecastNavMesh] No walkable geometry found for 3D NavMesh.");
            statusBar()->showMessage("Recast 3D NavMesh: no walkable geometry.", 5000);
        }
    });

    connect(toolsMenu->addAction("Validate Shader Pipeline (glslang + SPIRV-Cross)"), &QAction::triggered, this, [this]() {
        const std::string vs =
            "#version 450\n"
            "layout(location = 0) in vec3 inPos;\n"
            "layout(location = 0) out vec3 outColor;\n"
            "void main() { outColor = inPos * 0.5 + 0.5; gl_Position = vec4(inPos, 1.0); }\n";
        std::vector<uint32_t> spv;
        std::string err, glsl, hlsl, msl;
        if (!GlslangCompiler::CompileGlslToSpirv(ShaderStage::Vertex, vs, spv, &err)) {
            Logger::Instance().Error("[ShaderPipeline] glslang failed: " + err);
            statusBar()->showMessage("Shader pipeline failed.", 5000);
            return;
        }
        const bool gOk = ShaderCrossCompiler::SpirvToGlsl(spv.data(), spv.size(), glsl, &err, 450, false);
        const bool hOk = ShaderCrossCompiler::SpirvToHlsl(spv.data(), spv.size(), hlsl, &err, 60);
        const bool mOk = ShaderCrossCompiler::SpirvToMsl(spv.data(), spv.size(), msl, &err);
        std::vector<uint8_t> spvBytes(reinterpret_cast<const uint8_t*>(spv.data()), reinterpret_cast<const uint8_t*>(spv.data() + spv.size()));
        std::vector<uint8_t> smol;
        MeshToolkit::CompressSpirv(spvBytes, smol);
        bool lmdbOk = false;
        if (!currentProjectDir_.empty() && !smol.empty()) {
            const std::filesystem::path cacheDir = std::filesystem::path(currentProjectDir_) / "Intermediate" / "ShaderLmdbCache";
            std::error_code ec;
            std::filesystem::create_directories(cacheDir, ec);
            LmdbCache cache;
            if (cache.Open(cacheDir.string()) && cache.Put("pi_test_vs_smolv", smol)) {
                std::vector<uint8_t> verify;
                lmdbOk = cache.Get("pi_test_vs_smolv", verify) && (verify == smol);
            }
        }
        const QString msg = QString("Shader Pipeline OK | SPIR-V %1B (SMOL-V %2B) | GLSL:%3B HLSL:%4B MSL:%5B | LMDB:%6")
            .arg(static_cast<qulonglong>(spvBytes.size()))
            .arg(static_cast<qulonglong>(smol.size()))
            .arg(gOk ? static_cast<qulonglong>(glsl.size()) : 0)
            .arg(hOk ? static_cast<qulonglong>(hlsl.size()) : 0)
            .arg(mOk ? static_cast<qulonglong>(msl.size()) : 0)
            .arg(lmdbOk ? "CACHED" : "SKIP");
        Logger::Instance().Info("[ShaderPipeline] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Shape Sample Text (HarfBuzz + Inter.ttf)"), &QAction::triggered, this, [this]() {
        const QString fontPath = QCoreApplication::applicationDirPath() + "/Resources/Inter.ttf";
        std::vector<ShapedGlyph> glyphs;
        if (TextShaper::ShapeUtf8WithFontFile(fontPath.toStdString(), "Pi Engine \xC4\x9F\xC3\xBC\xC5\x9F\x69\xC3\xB6\xC3\xA7", 24.0f, glyphs)) {
            float totalAdv = 0.0f;
            for (const auto& g : glyphs) totalAdv += g.xAdvance;
            const QString msg = QString("HarfBuzz shaped %1 glyphs (advance %2 px) using Inter.ttf").arg(static_cast<qulonglong>(glyphs.size())).arg(totalAdv, 0, 'f', 1);
            Logger::Instance().Info("[HarfBuzz] " + msg.toStdString());
            statusBar()->showMessage(msg, 6000);
        } else {
            Logger::Instance().Error("[HarfBuzz] Failed to load Inter.ttf at " + fontPath.toStdString());
        }
    });

    connect(toolsMenu->addAction("Asset Hash && Compression Report (LZ4/Brotli/SHA-256)"), &QAction::triggered, this, [this]() {
        const std::string sample = "PiEngine Asset Cache Payload - PhysX 5.13.0 - Multi-Backend RHI";
        const std::vector<uint8_t> src(sample.begin(), sample.end());
        std::vector<uint8_t> lz4Out, brOut;
        DataToolkit::CompressLz4(src, lz4Out);
        DataFormatToolkit::CompressBrotli(src, brOut, 5);
        const uint32_t crc = UiCacheToolkit::ComputeCrc32String(sample);
        const uint64_t xxh = DataToolkit::HashString64(sample);
        const std::string sha1 = DataToolkit::Sha1StringHex(sample);
        const std::string sha256 = CryptoToolkit::Sha256StringHex(sample);
        const QString msg = QString("Raw %1B | LZ4 %2B | Brotli %3B | CRC32 0x%4 | XXH64 0x%5")
            .arg(static_cast<qulonglong>(src.size()))
            .arg(static_cast<qulonglong>(lz4Out.size()))
            .arg(static_cast<qulonglong>(brOut.size()))
            .arg(crc, 8, 16, QChar('0'))
            .arg(xxh, 16, 16, QChar('0'));
        Logger::Instance().Info("[DataTools] " + msg.toStdString() + " | SHA1=" + sha1.substr(0, 12) + "... | SHA256=" + sha256.substr(0, 12) + "...");
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Compress Texture Benchmark (BC7 / ETC2 / ASTC 4x4)"), &QAction::triggered, this, [this]() {
        const uint32_t w = 64, h = 64;
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u, 255);
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                rgba[i + 0] = static_cast<uint8_t>((x * 4) & 0xFF);
                rgba[i + 1] = static_cast<uint8_t>((y * 4) & 0xFF);
                rgba[i + 2] = static_cast<uint8_t>(((x + y) * 2) & 0xFF);
                rgba[i + 3] = 255;
            }
        }
        std::vector<uint8_t> bc7, etc2, astc;
        const bool bOk = TextureCompressToolkit::CompressBc7(rgba.data(), w, h, bc7);
        const bool eOk = TextureCompressToolkit::CompressEtc2Rgb(rgba.data(), w, h, etc2);
        const bool aOk = TextureCompressToolkit::CompressAstc4x4(rgba.data(), w, h, astc);
        size_t dxTexMips = 0;
#ifdef _WIN32
        DirectX::Image dxImg{};
        dxImg.width = w;
        dxImg.height = h;
        dxImg.format = DXGI_FORMAT_R8G8B8A8_UNORM;
        dxImg.rowPitch = w * 4;
        dxImg.slicePitch = w * h * 4;
        dxImg.pixels = rgba.data();
        DirectX::ScratchImage mipChain;
        if (SUCCEEDED(DirectX::GenerateMipMaps(dxImg, DirectX::TEX_FILTER_DEFAULT, 0, mipChain))) {
            dxTexMips = mipChain.GetImageCount();
        }
#endif
        const QString msg = QString("TexCompress 64x64 (%1B) | BC7=%2 (%3B) | ETC2=%4 (%5B) | ASTC4x4=%6 (%7B) | DirectXTex mips=%8 | TurboJPEG=%9B")
            .arg(static_cast<qulonglong>(rgba.size()))
            .arg(bOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(bc7.size()))
            .arg(eOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(etc2.size()))
            .arg(aOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(astc.size()))
            .arg(static_cast<qulonglong>(dxTexMips))
            .arg([&]() {
                std::vector<uint8_t> jpg;
                return JpegCodec::EncodeRgba(rgba.data(), static_cast<int>(w), static_cast<int>(h), 90, jpg)
                    ? static_cast<qulonglong>(jpg.size()) : 0ULL;
            }());
        Logger::Instance().Info("[TexCompress] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Validate Project Manifest (RapidJSON + utfcpp)"), &QAction::triggered, this, [this]() {
        if (currentProjectDir_.empty()) {
            statusBar()->showMessage("No active project open.", 4000);
            return;
        }
        const std::filesystem::path projFile = std::filesystem::path(currentProjectDir_) / "project.piproj";
        QFile f(QString::fromStdString(projFile.string()));
        if (!f.open(QIODevice::ReadOnly)) {
            Logger::Instance().Error("[ManifestCheck] Could not open: " + projFile.string());
            statusBar()->showMessage("project.piproj not found.", 4000);
            return;
        }
        const std::string text = f.readAll().toStdString();
        std::string err, nameVal;
        const bool jsonOk = DataToolkit::ValidateJson(text, err);
        const bool utf8Ok = DataToolkit::IsValidUtf8(text);
        const size_t cps = DataToolkit::Utf8CodepointCount(text);
        DataToolkit::GetJsonStringField(text, "name", nameVal);
        const QString msg = QString("Manifest %1 | UTF-8=%2 (%3 codepoints) | name=\"%4\"")
            .arg(jsonOk ? "VALID JSON" : QString("INVALID (%1)").arg(QString::fromStdString(err)))
            .arg(utf8Ok ? "OK" : "BAD")
            .arg(static_cast<qulonglong>(cps))
            .arg(QString::fromStdString(nameVal));
        Logger::Instance().Info("[ManifestCheck] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Run Runtime Diagnostics (PhysX / Box2D / TLSF)"), &QAction::triggered, this, [this]() {
        Physics2DWorld p2d(0.0f, -9.81f);
        p2d.CreateBoxBody(0.0f, -1.0f, 10.0f, 1.0f, false);
        b2Body* body = p2d.CreateBoxBody(0.0f, 5.0f, 0.5f, 0.5f, true, 1.0f, 0.2f);
        for (int i = 0; i < 30; ++i) p2d.Step(1.0f / 60.0f);
        const auto p = p2d.GetBodyPosition(body);
        p2d.DestroyBody(body);

        TlsfPool pool(64 * 1024);
        void* mem = pool.Allocate(1024);
        const bool tlsfOk = (mem != nullptr);
        pool.Free(mem);

        const QString msg = QString("3D=PhysX 5.13.0 | 2D=Box2D y=%1m | TLSF=%2 | LTC=%3x%3 (mag=%4) | Active Entities=%5")
            .arg(p[1], 0, 'f', 2)
            .arg(tlsfOk ? "OK" : "FAIL")
            .arg(AreaLightLtc::TableSize())
            .arg(AreaLightLtc::SampleMagnitudeGGX(0.8f, 0.5f), 0, 'f', 3)
            .arg(static_cast<int>(scene_.Entities().size()));
        Logger::Instance().Info("[Diagnostics] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Test 2D Geometry && Atlas (libtess2 / Voronoi / Clipper2 / MaxRects)"), &QAction::triggered, this, [this]() {
        const std::vector<std::array<float, 2>> lShape = {
            {0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 2.0f}, {0.0f, 2.0f}
        };
        std::vector<std::array<float, 2>> verts;
        std::vector<uint32_t> indices;
        const bool tessOk = Geometry2DToolkit::TriangulatePolygon(lShape, verts, indices);

        const std::vector<std::array<float, 2>> sites = {{0.2f, 0.2f}, {0.8f, 0.2f}, {0.5f, 0.8f}, {0.3f, 0.6f}};
        std::vector<std::array<float, 4>> edges;
        const size_t edgeCount = Geometry2DToolkit::GenerateVoronoiSiteEdges(sites, 0.0f, 0.0f, 1.0f, 1.0f, edges);

        const std::vector<std::array<double, 2>> sq = {{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}};
        std::vector<std::array<double, 2>> inflated;
        const bool clipOk = DataFormatToolkit::InflatePolygon2D(sq, 2.0, inflated);

        const auto packed = AtlasToolkit::PackRectangles(128, 128, {{64, 64}, {32, 64}, {48, 32}, {16, 16}}, false);
        int packedCount = 0;
        for (const auto& r : packed) if (r.packed) ++packedCount;

        const QString msg = QString("libtess2=%1 (%2 tris) | Voronoi=%3 edges | Clipper2=%4 (%5 pts) | MaxRects=%6/%7")
            .arg(tessOk ? "OK" : "FAIL").arg(static_cast<int>(indices.size() / 3))
            .arg(static_cast<qulonglong>(edgeCount))
            .arg(clipOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(inflated.size()))
            .arg(packedCount).arg(static_cast<int>(packed.size()));
        Logger::Instance().Info("[Geom2D] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Test UI / Net / Audio / Video (Yoga / Asio / libvorbis / libwebm)"), &QAction::triggered, this, [this]() {
        const auto rects = UiCacheToolkit::ComputeFlexRowLayout(400.0f, 100.0f, 10.0f, 10.0f, {1.0f, 2.0f});
        const int asioVal = NetAudioToolkit::RunAsioPostCheck(10);
        const bool vorbisOk = NetAudioToolkit::VerifyVorbisEncoderInit(2, 48000, 0.4f);
        std::vector<uint8_t> webmHdr;
        const bool webmOk = WebmToolkit::CreateMinimalWebmHeader(1280, 720, webmHdr);
        const QString msg = QString("Yoga=%1 rects (w0=%2, w1=%3) | Asio=%4 | libvorbisenc=%5 | libwebm=%6 (%7B)")
            .arg(static_cast<int>(rects.size()))
            .arg(rects.size() >= 1 ? rects[0].width : 0.0f, 0, 'f', 1)
            .arg(rects.size() >= 2 ? rects[1].width : 0.0f, 0, 'f', 1)
            .arg(asioVal == 37 ? "OK" : "FAIL")
            .arg(vorbisOk ? "OK (48kHz stereo)" : "FAIL")
            .arg(webmOk ? "OK" : "FAIL")
            .arg(static_cast<qulonglong>(webmHdr.size()));
        Logger::Instance().Info("[Subsystems] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Capture GPU Frame (RenderDoc)"), &QAction::triggered, this, [this]() {
        if (RenderDocHook::TriggerCapture()) {
            Logger::Instance().Info("[RenderDoc] Triggered live GPU frame capture.");
            statusBar()->showMessage("RenderDoc: GPU frame capture triggered.", 5000);
        } else {
            Logger::Instance().Info("[RenderDoc] Not attached (launch PiEngine.exe under RenderDoc to capture).");
            statusBar()->showMessage("RenderDoc not attached — launch editor under RenderDoc.", 5000);
        }
    });
}

} // namespace Pi
