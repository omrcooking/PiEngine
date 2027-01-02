#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>

#include "Core/AiSystem.hpp"
#include "Core/AreaLightLtc.hpp"
#include "Core/AtlasToolkit.hpp"
#include "Core/CryptoToolkit.hpp"
#include "Core/DataToolkit.hpp"
#include "Core/EngineSelfTest.hpp"
#include "Core/GlslangCompiler.hpp"
#include "Core/ImageIO.hpp"
#include "Core/JpegCodec.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/Mesh.hpp"
#include "Core/MeshToolkit.hpp"
#include "Core/NavGrid.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Physics2DWorld.hpp"
#include "Core/DataFormatToolkit.hpp"
#include "Core/UiCacheToolkit.hpp"
#include "Core/NetAudioToolkit.hpp"
#include "Core/RecastNavMesh.hpp"
#include "Core/Scene.hpp"
#include "Core/ShaderCrossCompiler.hpp"
#include "Core/SqliteDb.hpp"
#include "Core/TextShaper.hpp"
#include "Core/TextureCompressToolkit.hpp"
#include "Core/UtilityToolkit.hpp"
#include "Core/WebmToolkit.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

TEST_CASE("MeshToolkit optimizes and simplifies sphere mesh", "[phase1][meshoptimizer]") {
    Pi::MeshData sphere = Pi::MeshGenerator::CreateSphere(24, 16);
    REQUIRE(sphere.vertices.size() > 100);
    REQUIRE(sphere.indices.size() > 300);

    Pi::MeshOptStats stats{};
    REQUIRE(Pi::MeshToolkit::OptimizeMesh(sphere, &stats));
    REQUIRE(stats.optimizedIndices == stats.originalIndices);
    REQUIRE(stats.optimizedVertices > 0);
    REQUIRE(stats.acmrAfter > 0.0f);

    std::vector<uint32_t> lod;
    REQUIRE(Pi::MeshToolkit::SimplifyMesh(sphere, sphere.indices.size() / 2, 0.05f, lod));
    REQUIRE(lod.size() < sphere.indices.size());
    REQUIRE(lod.size() >= 3);
}

TEST_CASE("MeshToolkit generates orthonormal MikkTSpace tangents", "[phase1][mikktspace]") {
    Pi::MeshData cube = Pi::MeshGenerator::CreateCube();
    std::vector<std::array<float, 4>> tangents;
    REQUIRE(Pi::MeshToolkit::GenerateTangents(cube, tangents));
    REQUIRE(tangents.size() == cube.vertices.size());

    for (const auto& t : tangents) {
        const float len = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        REQUIRE(len == Catch::Approx(1.0f).margin(0.05f));
        REQUIRE((t[3] == 1.0f || t[3] == -1.0f));
    }
}

TEST_CASE("SMOL-V compresses and roundtrips valid SPIR-V header", "[phase1][smol-v]") {
    // Minimal valid SPIR-V module: magic, version 1.0, generator, bound, schema + OpCapability Shader + OpMemoryModel
    const uint32_t words[] = {
        0x07230203u, 0x00010000u, 0u, 1u, 0u,
        (2u << 16) | 17u, 1u,           // OpCapability Shader
        (3u << 16) | 14u, 0u, 1u        // OpMemoryModel Logical GLSL450
    };
    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(words);
    std::vector<uint8_t> spv(ptr, ptr + sizeof(words));

    std::vector<uint8_t> compressed, restored;
    REQUIRE(Pi::MeshToolkit::CompressSpirv(spv, compressed));
    REQUIRE(Pi::MeshToolkit::DecompressSpirv(compressed, restored));
    REQUIRE(restored == spv);
}

TEST_CASE("ImageIO builds full mipmap chain down to 1x1", "[imageio]") {
    std::vector<uint8_t> rgba(32 * 32 * 4, 128);
    const auto mips = Pi::ImageIO::BuildMipChain(rgba.data(), 32, 32, 4);
    REQUIRE(mips.size() == 6);
    REQUIRE(mips.back().width == 1);
    REQUIRE(mips.back().height == 1);
    REQUIRE(mips.back().pixels[0] == 128);
}

TEST_CASE("MaterialAsset normalizes NaN and out-of-range fields", "[material]") {
    Pi::MaterialComponent m{};
    m.baseColor = {std::numeric_limits<float>::quiet_NaN(), 2.5f, -1.0f};
    m.roughness = std::numeric_limits<float>::infinity();
    m.metallic = 4.0f;
    Pi::MaterialAsset::ValidateAndNormalize(m);
    REQUIRE(std::isfinite(m.baseColor[0]));
    REQUIRE(m.baseColor[1] == Catch::Approx(1.0f));
    REQUIRE(m.baseColor[2] == Catch::Approx(0.0f));
    REQUIRE(m.roughness >= 0.04f);
    REQUIRE(m.roughness <= 1.0f);
    REQUIRE(m.metallic == Catch::Approx(1.0f));
}

TEST_CASE("IPhysicsWorld runs PhysX 5.13.0 raycast", "[physx]") {
    Pi::Scene s;
    s.Clear();
    Pi::Entity& floor = s.CreateEntity("Floor", Pi::PrimitiveType::Cube);
    floor.transform.position = {0.0f, -0.5f, 0.0f};
    floor.transform.scale = {10.0f, 1.0f, 10.0f};
    floor.physics.enabled = true;
    floor.physics.motionType = Pi::PhysicsMotionType::Static;

    Pi::PhysicsWorld pw;
    Pi::IPhysicsWorld& iface = pw;
    std::string err;
    REQUIRE(iface.Start(s, err));
    const auto hit = iface.Raycast({0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    REQUIRE(hit.hit);
    REQUIRE(hit.entityId == floor.id);
    iface.Stop();
}

TEST_CASE("AtlasToolkit generates xatlas UV2 lightmap atlas", "[phase2][xatlas]") {
    Pi::MeshData cube = Pi::MeshGenerator::CreateCube();
    Pi::LightmapAtlasResult atlas;
    REQUIRE(Pi::AtlasToolkit::GenerateLightmapAtlas(cube, atlas));
    REQUIRE(atlas.atlasWidth > 0);
    REQUIRE(atlas.atlasHeight > 0);
    REQUIRE(atlas.chartCount > 0);
    REQUIRE(atlas.uv2.size() >= cube.vertices.size());
    REQUIRE(atlas.indices.size() >= 3);
    for (const auto& uv : atlas.uv2) {
        REQUIRE(uv[0] >= 0.0f);
        REQUIRE(uv[0] <= 1.0f);
        REQUIRE(uv[1] >= 0.0f);
        REQUIRE(uv[1] <= 1.0f);
    }
}

TEST_CASE("AtlasToolkit packs rectangles without overlap and generates Sobol2D", "[phase2][rectbinpack][sobol]") {
    const std::vector<std::array<int, 2>> sizes = {{64, 64}, {32, 64}, {48, 32}, {16, 16}};
    const auto packed = Pi::AtlasToolkit::PackRectangles(128, 128, sizes, false);
    REQUIRE(packed.size() == sizes.size());
    for (const auto& r : packed) {
        REQUIRE(r.packed);
        REQUIRE(r.x >= 0);
        REQUIRE(r.y >= 0);
        REQUIRE(r.x + r.width <= 128);
        REQUIRE(r.y + r.height <= 128);
    }
    for (size_t i = 0; i < packed.size(); ++i) {
        for (size_t j = i + 1; j < packed.size(); ++j) {
            const auto& a = packed[i];
            const auto& b = packed[j];
            const bool disjoint = (a.x + a.width <= b.x) || (b.x + b.width <= a.x) ||
                                  (a.y + a.height <= b.y) || (b.y + b.height <= a.y);
            REQUIRE(disjoint);
        }
    }

    const auto s0 = Pi::AtlasToolkit::Sobol2D(0);
    const auto s1 = Pi::AtlasToolkit::Sobol2D(1);
    const auto s2 = Pi::AtlasToolkit::Sobol2D(2);
    REQUIRE(s0[0] >= 0.0f);
    REQUIRE(s0[0] < 1.0f);
    REQUIRE(s1[0] != s2[0]);
    REQUIRE(s1[1] != s2[1]);
}

TEST_CASE("DataToolkit compresses LZ4, hashes XXH64, validates XML and UTF-8", "[phase3][lz4][xxhash][tinyxml2][utfcpp]") {
    const std::string text = "PiEngine LZ4 roundtrip payload! PiEngine LZ4 roundtrip payload! 1234567890";
    std::vector<uint8_t> src(text.begin(), text.end());
    std::vector<uint8_t> comp, decomp;
    REQUIRE(Pi::DataToolkit::CompressLz4(src, comp));
    REQUIRE(Pi::DataToolkit::DecompressLz4(comp, src.size(), decomp));
    REQUIRE(decomp == src);

    const uint64_t h1 = Pi::DataToolkit::HashString64("PiEngine", 42);
    const uint64_t h2 = Pi::DataToolkit::HashString64("PiEngine", 42);
    const uint64_t h3 = Pi::DataToolkit::HashString64("PiEngine2", 42);
    REQUIRE(h1 == h2);
    REQUIRE(h1 != h3);

    std::string root, err;
    REQUIRE(Pi::DataToolkit::ValidateXml("<PiScene version=\"18\"><Entity name=\"A\"/></PiScene>", root, err));
    REQUIRE(root == "PiScene");
    REQUIRE_FALSE(Pi::DataToolkit::ValidateXml("<PiScene><Broken></PiScene>", root, err));

    const std::string tr = "\xC4\x9F\xC3\xBC\xC5\x9F\x69\xC3\xB6\xC3\xA7"; // "ğüşiöç"
    REQUIRE(Pi::DataToolkit::IsValidUtf8(tr));
    REQUIRE(Pi::DataToolkit::Utf8CodepointCount(tr) == 6);
    const std::string badUtf8 = "\xFF\xFE\x80";
    REQUIRE_FALSE(Pi::DataToolkit::IsValidUtf8(badUtf8));
}

TEST_CASE("Geometry2DToolkit triangulates concave L-shape via libtess2", "[phase4][libtess2]") {
    const std::vector<std::array<float, 2>> lShape = {
        {0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 2.0f}, {0.0f, 2.0f}
    };
    std::vector<std::array<float, 2>> verts;
    std::vector<uint32_t> indices;
    REQUIRE(Pi::Geometry2DToolkit::TriangulatePolygon(lShape, verts, indices));
    REQUIRE(verts.size() >= 6);
    REQUIRE(indices.size() >= 12); // 4 triangles for an L-shape
    REQUIRE((indices.size() % 3) == 0);
}

TEST_CASE("TlsfPool allocates/frees in O(1) and MiniRegex matches patterns", "[phase5][tlsf][tiny-regex-c]") {
    Pi::TlsfPool pool(64 * 1024);
    void* p1 = pool.Allocate(256);
    void* p2 = pool.Allocate(1024);
    REQUIRE(p1 != nullptr);
    REQUIRE(p2 != nullptr);
    REQUIRE(p1 != p2);
    pool.Free(p1);
    pool.Free(p2);
    void* p3 = pool.Allocate(512);
    REQUIRE(p3 != nullptr);
    pool.Free(p3);

    int matchLen = 0;
    REQUIRE(Pi::MiniRegex::Match("v[0-9]+\\.[0-9]+", "release v2027.1", &matchLen));
    REQUIRE(matchLen > 0);
    REQUIRE_FALSE(Pi::MiniRegex::Match("^[0-9]+$", "PiEngine"));
}

TEST_CASE("DataToolkit validates JSON with RapidJSON and computes stb_perlin noise", "[phase3][phase4][rapidjson][stb]") {
    std::string err;
    REQUIRE(Pi::DataToolkit::ValidateJson("{\"engine\":\"PiEngine\",\"version\":15}", err));
    std::string val;
    REQUIRE(Pi::DataToolkit::GetJsonStringField("{\"engine\":\"PiEngine\",\"version\":15}", "engine", val));
    REQUIRE(val == "PiEngine");
    REQUIRE_FALSE(Pi::DataToolkit::ValidateJson("{broken json", err));

    const float n1 = Pi::DataToolkit::PerlinNoise2D(1.25f, 2.5f);
    const float n2 = Pi::DataToolkit::PerlinNoise2D(1.25f, 2.5f);
    REQUIRE(std::isfinite(n1));
    REQUIRE(n1 == Catch::Approx(n2));
    REQUIRE(n1 >= -1.0f);
    REQUIRE(n1 <= 1.0f);
}

TEST_CASE("Geometry2DToolkit generates Voronoi diagram edges", "[phase4][voronoi]") {
    const std::vector<std::array<float, 2>> sites = {
        {0.2f, 0.2f}, {0.8f, 0.2f}, {0.5f, 0.8f}, {0.3f, 0.6f}
    };
    std::vector<std::array<float, 4>> edges;
    REQUIRE(Pi::Geometry2DToolkit::GenerateVoronoiSiteEdges(sites, 0.0f, 0.0f, 1.0f, 1.0f, edges) > 0);
    REQUIRE(edges.size() >= 4);
}

TEST_CASE("SqliteDb indexes and queries assets in memory", "[phase5][sqlite]") {
    Pi::SqliteDb db;
    std::string err;
    REQUIRE(db.Open(":memory:", &err));
    REQUIRE(db.EnsureAssetTable(&err));
    REQUIRE(db.UpsertAsset("mesh_cube", "Assets/cube.fbx", "mesh", 4096, 123456789ULL));
    REQUIRE(db.UpsertAsset("tex_albedo", "Assets/albedo.png", "texture", 65536, 987654321ULL));
    REQUIRE(db.CountAssets() == 2);

    std::string outPath;
    REQUIRE(db.FindAssetPath("mesh_cube", outPath));
    REQUIRE(outPath == "Assets/cube.fbx");
    REQUIRE_FALSE(db.FindAssetPath("missing", outPath));
    db.Close();
}

TEST_CASE("Physics2DWorld simulates Box2D falling body for Paper2D", "[phase4][box2d]") {
    Pi::Physics2DWorld world(0.0f, -9.81f);
    world.CreateBoxBody(0.0f, -1.0f, 10.0f, 1.0f, false);
    b2Body* box = world.CreateBoxBody(0.0f, 5.0f, 0.5f, 0.5f, true, 1.0f, 0.2f);
    REQUIRE(box != nullptr);
    for (int i = 0; i < 60; ++i) {
        world.Step(1.0f / 60.0f);
    }
    const auto pos = world.GetBodyPosition(box);
    REQUIRE(pos[1] < 5.0f);
    REQUIRE(pos[1] >= 0.0f);
    world.DestroyBody(box);
}

TEST_CASE("DataFormatToolkit compresses Brotli, offsets Clipper2, validates YAML, and converts doubles", "[v16][brotli][clipper2][libyaml][double-conversion]") {
    const std::string text = "PiEngine Brotli compression test payload! PiEngine Brotli compression test payload! 2027.1.0f16";
    std::vector<uint8_t> src(text.begin(), text.end());
    std::vector<uint8_t> comp, decomp;
    REQUIRE(Pi::DataFormatToolkit::CompressBrotli(src, comp, 5));
    REQUIRE(comp.size() < src.size());
    REQUIRE(Pi::DataFormatToolkit::DecompressBrotli(comp, decomp));
    REQUIRE(decomp == src);

    const std::vector<std::array<double, 2>> sq = {{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}};
    std::vector<std::array<double, 2>> inflated;
    REQUIRE(Pi::DataFormatToolkit::InflatePolygon2D(sq, 2.0, inflated));
    REQUIRE(inflated.size() >= 4);

    std::string yamlErr;
    REQUIRE(Pi::DataFormatToolkit::ValidateYaml("engine: PiEngine\nversion: 2027.1.0f16\nphysics: PhysX\n", yamlErr));
    REQUIRE_FALSE(Pi::DataFormatToolkit::ValidateYaml("engine: [unclosed", yamlErr));

    const std::string s = Pi::DataFormatToolkit::DoubleToShortestString(3.141592653589793);
    double parsed = 0.0;
    REQUIRE(Pi::DataFormatToolkit::StringToDouble(s, parsed));
    REQUIRE(parsed == Catch::Approx(3.141592653589793).epsilon(1e-12));
}

TEST_CASE("RecastNavMesh builds 3D navmesh and finds path on flat floor", "[v16][recast]") {
    const std::vector<float> verts = {
        -10.0f, 0.0f, -10.0f,
         10.0f, 0.0f, -10.0f,
         10.0f, 0.0f,  10.0f,
        -10.0f, 0.0f,  10.0f
    };
    const std::vector<int> tris = {0, 2, 1, 0, 3, 2};

    Pi::RecastNavMesh nav;
    REQUIRE(nav.Build(verts, tris));
    REQUIRE(nav.IsBuilt());

    std::vector<std::array<float, 3>> path;
    REQUIRE(nav.FindPath({-5.0f, 0.0f, -5.0f}, {5.0f, 0.0f, 5.0f}, path));
    REQUIRE(path.size() >= 2);

    Pi::AiSystem ai;
    ai.SetNavMesh3D(&nav);
    std::vector<std::array<float, 3>> aiPath;
    REQUIRE(ai.QueryPath3D({-5.0f, 0.0f, -5.0f}, {5.0f, 0.0f, 5.0f}, aiPath));
    REQUIRE(aiPath.size() >= 2);
}

TEST_CASE("UiCacheToolkit computes Yoga flexbox layout, LMDB cache, and zlib CRC32", "[v17][yoga][lmdb][crc32]") {
    const auto rects = Pi::UiCacheToolkit::ComputeFlexRowLayout(400.0f, 100.0f, 10.0f, 10.0f, {1.0f, 2.0f});
    REQUIRE(rects.size() == 2);
    REQUIRE(rects[0].x == Catch::Approx(10.0f));
    REQUIRE(rects[0].width == Catch::Approx(123.33f).margin(1.0f));
    REQUIRE(rects[1].width == Catch::Approx(246.66f).margin(1.0f));

    const uint32_t c1 = Pi::UiCacheToolkit::ComputeCrc32String("PiEngine");
    const uint32_t c2 = Pi::UiCacheToolkit::ComputeCrc32String("PiEngine");
    const uint32_t c3 = Pi::UiCacheToolkit::ComputeCrc32String("PiEngine2");
    REQUIRE(c1 == c2);
    REQUIRE(c1 != c3);

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "pi_lmdb_test_v17";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    {
        Pi::LmdbCache cache;
        REQUIRE(cache.Open(tmpDir.string()));
        const std::vector<uint8_t> payload = {0xDE, 0xAD, 0xBE, 0xEF, 0x17};
        REQUIRE(cache.Put("shader_pbr_vs", payload));
        std::vector<uint8_t> got;
        REQUIRE(cache.Get("shader_pbr_vs", got));
        REQUIRE(got == payload);
        REQUIRE_FALSE(cache.Get("missing_key", got));
        cache.Close();
    }
    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("TextureCompressToolkit compresses RGBA8 to ETC2 RGB and BC7", "[v18][etcpak][bc7]") {
    std::vector<uint8_t> rgba(16 * 16 * 4, 0);
    for (uint32_t y = 0; y < 16; ++y) {
        for (uint32_t x = 0; x < 16; ++x) {
            const size_t i = (static_cast<size_t>(y) * 16 + x) * 4;
            rgba[i + 0] = static_cast<uint8_t>(x * 16);
            rgba[i + 1] = static_cast<uint8_t>(y * 16);
            rgba[i + 2] = 128;
            rgba[i + 3] = 255;
        }
    }

    std::vector<uint8_t> etc2;
    REQUIRE(Pi::TextureCompressToolkit::CompressEtc2Rgb(rgba.data(), 16, 16, etc2));
    REQUIRE(etc2.size() == 16 * 8); // 4x4 blocks * 8 bytes

    std::vector<uint8_t> bc7;
    REQUIRE(Pi::TextureCompressToolkit::CompressBc7(rgba.data(), 16, 16, bc7));
    REQUIRE(bc7.size() == 16 * 16); // 4x4 blocks * 16 bytes

    std::vector<uint8_t> astc;
    REQUIRE(Pi::TextureCompressToolkit::CompressAstc4x4(rgba.data(), 16, 16, astc));
    REQUIRE(astc.size() == 16 * 16); // 4x4 blocks * 16 bytes

    // RFC 3174 SHA-1 test vector for "abc"
    REQUIRE(Pi::DataToolkit::Sha1StringHex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST_CASE("NetAudioToolkit runs standalone Asio io_context and initializes libvorbisenc", "[v19][asio][vorbis]") {
    REQUIRE(Pi::NetAudioToolkit::RunAsioPostCheck(10) == 37);
    REQUIRE(Pi::NetAudioToolkit::VerifyVorbisEncoderInit(2, 48000, 0.4f));
}

TEST_CASE("ShaderCrossCompiler translates real Vulkan SPIR-V to GLSL, HLSL, and Metal MSL", "[v20][spirv-cross]") {
    // Load one of the real glslc-compiled SPIR-V shaders from build/generated/spv/line_vert.spv if present.
    const std::filesystem::path spvPath = "build/generated/spv/line_vert.spv";
    if (!std::filesystem::exists(spvPath)) {
        SUCCEED("Skipped: line_vert.spv not present in working directory");
        return;
    }
    std::ifstream in(spvPath, std::ios::binary);
    REQUIRE(in.is_open());
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(bytes.size() >= 20);
    REQUIRE((bytes.size() % 4) == 0);
    const uint32_t* words = reinterpret_cast<const uint32_t*>(bytes.data());
    const size_t wordCount = bytes.size() / 4;

    std::string glsl, hlsl, msl, err;
    REQUIRE(Pi::ShaderCrossCompiler::SpirvToGlsl(words, wordCount, glsl, &err, 450, false));
    REQUIRE(glsl.find("#version 450") != std::string::npos);

    REQUIRE(Pi::ShaderCrossCompiler::SpirvToHlsl(words, wordCount, hlsl, &err, 60));
    REQUIRE(hlsl.find("main") != std::string::npos);

    REQUIRE(Pi::ShaderCrossCompiler::SpirvToMsl(words, wordCount, msl, &err));
    REQUIRE(msl.find("metal_stdlib") != std::string::npos);
}

TEST_CASE("CryptoToolkit computes SHA-256 and Base64 via mbed TLS v3.6.2", "[v22][mbedtls]") {
    // NIST FIPS 180-4 SHA-256 test vector for "abc"
    REQUIRE(Pi::CryptoToolkit::Sha256StringHex("abc") ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    const std::string raw = "PiEngine-mbedTLS-v2027.1.0f22";
    std::vector<uint8_t> src(raw.begin(), raw.end());
    std::string b64;
    REQUIRE(Pi::CryptoToolkit::Base64Encode(src, b64));
    REQUIRE(!b64.empty());

    std::vector<uint8_t> decoded;
    REQUIRE(Pi::CryptoToolkit::Base64Decode(b64, decoded));
    REQUIRE(decoded == src);
}

TEST_CASE("TextShaper shapes Turkish UTF-8 text via HarfBuzz and Inter.ttf", "[v23][harfbuzz]") {
    const std::filesystem::path fontPath = "Source/Editor/Resources/Inter.ttf";
    if (!std::filesystem::exists(fontPath)) {
        SUCCEED("Skipped: Inter.ttf not present in working directory");
        return;
    }
    const std::string text = "Pi \xC4\x9F\xC3\xBC\xC5\x9F\x69\xC3\xB6\xC3\xA7"; // "Pi ğüşiöç"
    std::vector<Pi::ShapedGlyph> glyphs;
    REQUIRE(Pi::TextShaper::ShapeUtf8WithFontFile(fontPath.string(), text, 24.0f, glyphs));
    REQUIRE(glyphs.size() == 9);
    float totalAdv = 0.0f;
    for (const auto& g : glyphs) {
        totalAdv += g.xAdvance;
    }
    REQUIRE(totalAdv > 20.0f);
}

TEST_CASE("EngineSelfTest suite runs all 44 built-in checks with zero failures", "[selftest]") {
    const Pi::SelfTestReport report = Pi::EngineSelfTest::RunAll();
    for (const auto& c : report.cases) {
        INFO(c.name << ": " << c.detail);
        CHECK(c.passed);
    }
    REQUIRE(report.failed == 0);
    REQUIRE(report.passed >= 44);
}

TEST_CASE("GlslangCompiler compiles GLSL 450 -> SPIR-V -> SPIRV-Cross (HLSL/GLSL/MSL) end-to-end", "[v24][glslang][spirv-cross]") {
    const std::string vs =
        "#version 450\n"
        "layout(location = 0) in vec3 inPos;\n"
        "layout(location = 0) out vec3 outColor;\n"
        "void main() {\n"
        "    outColor = inPos * 0.5 + 0.5;\n"
        "    gl_Position = vec4(inPos, 1.0);\n"
        "}\n";

    std::vector<uint32_t> spv;
    std::string err;
    REQUIRE(Pi::GlslangCompiler::CompileGlslToSpirv(Pi::ShaderStage::Vertex, vs, spv, &err));
    REQUIRE(spv.size() > 20);
    REQUIRE(spv[0] == 0x07230203u); // SPIR-V magic number

    std::string glsl, hlsl, msl;
    REQUIRE(Pi::ShaderCrossCompiler::SpirvToGlsl(spv.data(), spv.size(), glsl, &err, 450, false));
    REQUIRE(glsl.find("outColor") != std::string::npos);

    REQUIRE(Pi::ShaderCrossCompiler::SpirvToHlsl(spv.data(), spv.size(), hlsl, &err, 60));
    REQUIRE(hlsl.find("SV_Position") != std::string::npos);

    REQUIRE(Pi::ShaderCrossCompiler::SpirvToMsl(spv.data(), spv.size(), msl, &err));
    REQUIRE(msl.find("metal_stdlib") != std::string::npos);
}

TEST_CASE("JpegCodec encodes and decodes RGBA images via libjpeg-turbo 3.0.4", "[v37][libjpeg-turbo]") {
    std::vector<uint8_t> rgba(32 * 32 * 4, 255);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const size_t i = static_cast<size_t>((y * 32 + x) * 4);
            rgba[i + 0] = static_cast<uint8_t>(x * 8);
            rgba[i + 1] = static_cast<uint8_t>(y * 8);
            rgba[i + 2] = 180;
            rgba[i + 3] = 255;
        }
    }
    std::vector<uint8_t> jpeg;
    REQUIRE(Pi::JpegCodec::EncodeRgba(rgba.data(), 32, 32, 90, jpeg));
    REQUIRE(jpeg.size() > 64);

    int dw = 0, dh = 0;
    std::vector<uint8_t> decoded;
    REQUIRE(Pi::JpegCodec::DecodeToRgba(jpeg.data(), jpeg.size(), dw, dh, decoded));
    REQUIRE(dw == 32);
    REQUIRE(dh == 32);
    REQUIRE(decoded.size() == 32 * 32 * 4);

    // End-to-end ImageIO JPEG pipeline (SaveJpeg + LoadImageFromMemory via libjpeg-turbo)
    const std::string tmpJpg = (std::filesystem::temp_directory_path() / "pi_imageio_turbo_test.jpg").string();
    const std::string tmpAutoPng = (std::filesystem::temp_directory_path() / "pi_imageio_auto_test.png").string();
    const std::string tmpAutoJpg = (std::filesystem::temp_directory_path() / "pi_imageio_auto_test.jpg").string();
    std::string ioErr;
    REQUIRE(Pi::ImageIO::SaveJpeg(tmpJpg, 32, 32, rgba.data(), 90, ioErr));
    Pi::ImageRGBA loaded;
    REQUIRE(Pi::ImageIO::LoadImage(tmpJpg, loaded, ioErr));
    REQUIRE(loaded.width == 32);
    REQUIRE(loaded.height == 32);
    REQUIRE(loaded.pixels.size() == 32 * 32 * 4);
    REQUIRE(Pi::ImageIO::SaveAuto(tmpAutoPng, 32, 32, rgba.data(), ioErr));
    REQUIRE(Pi::ImageIO::SaveAuto(tmpAutoJpg, 32, 32, rgba.data(), ioErr));
    {
        std::ifstream fPng(tmpAutoPng, std::ios::binary);
        uint8_t sig[4]{};
        fPng.read(reinterpret_cast<char*>(sig), 4);
        REQUIRE(sig[0] == 0x89);
        REQUIRE(sig[1] == 'P');
        REQUIRE(sig[2] == 'N');
        REQUIRE(sig[3] == 'G');
    }
    {
        std::ifstream fJpg(tmpAutoJpg, std::ios::binary);
        uint8_t sig[3]{};
        fJpg.read(reinterpret_cast<char*>(sig), 3);
        REQUIRE(sig[0] == 0xFF);
        REQUIRE(sig[1] == 0xD8);
        REQUIRE(sig[2] == 0xFF);
    }
    std::filesystem::remove(tmpJpg);
    std::filesystem::remove(tmpAutoPng);
    std::filesystem::remove(tmpAutoJpg);
}

TEST_CASE("AreaLightLtc samples Heitz GGX LTC lookup tables", "[v39][ltc_code]") {
    REQUIRE(Pi::AreaLightLtc::TableSize() >= 32);
    const auto m = Pi::AreaLightLtc::SampleMatrixGGX(0.8f, 0.5f);
    const float mag = Pi::AreaLightLtc::SampleMagnitudeGGX(0.8f, 0.5f);
    REQUIRE(std::isfinite(m[0]));
    REQUIRE(std::isfinite(m[4]));
    REQUIRE(std::isfinite(m[8]));
    REQUIRE(mag > 0.0f);
    REQUIRE(mag <= 1.01f);

    // GPU-ready inverse LTC LUT texture packing (RGBA32F)
    std::vector<float> lut;
    Pi::AreaLightLtc::PackInverseMatrixLutRGBA32F(lut);
    const uint32_t sz = Pi::AreaLightLtc::TableSize();
    REQUIRE(lut.size() == static_cast<size_t>(sz) * sz * 4u);

    // Heitz 2016 LTC quad area-light form factor evaluation
    const std::array<std::array<float, 3>, 4> overheadQuad{{
        { -1.0f, 2.0f, -1.0f },
        {  1.0f, 2.0f, -1.0f },
        {  1.0f, 2.0f,  1.0f },
        { -1.0f, 2.0f,  1.0f }
    }};
    const float ffOverhead = Pi::AreaLightLtc::EvaluateQuadFormFactor(
        { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, overheadQuad, 0.5f, true);
    REQUIRE(ffOverhead > 0.05f);
    REQUIRE(ffOverhead <= 1.0f);
}

TEST_CASE("WebmToolkit round-trips EBML WebM header via libwebm mkvmuxer & mkvparser", "[v41][v68][libwebm]") {
    std::vector<uint8_t> webm;
    REQUIRE(Pi::WebmToolkit::CreateMinimalWebmHeader(1280, 720, webm));
    REQUIRE(webm.size() >= 32);
    REQUIRE(webm[0] == 0x1A);
    REQUIRE(webm[1] == 0x45);
    REQUIRE(webm[2] == 0xDF);
    REQUIRE(webm[3] == 0xA3);

    Pi::WebmInfo info{};
    REQUIRE(Pi::WebmToolkit::ProbeWebmInfo(webm.data(), webm.size(), info));
    REQUIRE(info.valid);
    REQUIRE(info.width == 1280);
    REQUIRE(info.height == 720);
    REQUIRE(info.trackCount == 1);
    REQUIRE(info.writingApp == "PiEngine");
}

int main(int argc, char* argv[]) {
    return Catch::Session().run(argc, argv);
}
