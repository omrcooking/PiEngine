#include "Core/EngineSelfTest.hpp"
#include "Core/Animator.hpp"
#include "Core/AsyncTaskQueue.hpp"
#include "Core/AudioEngine.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Blueprint.hpp"
#include "Core/BuildingGenerator.hpp"
#include "Core/Camera.hpp"
#include "Core/CameraPath.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/VideoEncoder.hpp"
#include "Core/World.hpp"
#include "Core/AiSystem.hpp"
#include "Core/AreaLightLtc.hpp"
#include "Core/AtlasToolkit.hpp"
#include "Core/CryptoToolkit.hpp"
#include "Core/DataToolkit.hpp"
#include "Core/EnhancedInput.hpp"
#include "Core/GlslangCompiler.hpp"
#include "Core/IRenderer.hpp"
#include "Core/SaveGame.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/MeshToolkit.hpp"
#include "Core/MovieRenderQueue.hpp"
#include "Core/NetDriver.hpp"
#include "Core/ModelImporter.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/NavGrid.hpp"
#include "Core/DataFormatToolkit.hpp"
#include "Core/UiCacheToolkit.hpp"
#include "Core/NetAudioToolkit.hpp"
#include "Core/Physics2DWorld.hpp"
#include "Core/RecastNavMesh.hpp"
#include "Core/ShaderCrossCompiler.hpp"
#include "Core/SqliteDb.hpp"
#include "Core/WebmToolkit.hpp"
#include "Core/ZipArchive.hpp"
#include "Core/PbrTextureGenerator.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/ScriptEngine.hpp"
#include "Core/Spline.hpp"
#include "Core/SplineMeshGenerator.hpp"
#include "Core/TerrainGenerator.hpp"
#include "Core/TerrainSculptor.hpp"
#include "Core/TimeOfDay.hpp"
#include "Core/UnrealAssetLoader.hpp"
#include "Core/UsdLoader.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#ifdef LoadImage
#undef LoadImage
#endif

namespace Pi {

SelfTestReport EngineSelfTest::RunAll() {
    namespace fs = std::filesystem;
    SelfTestReport report;

    std::error_code ec;
    const fs::path tmpDir = fs::temp_directory_path(ec) / "pi_engine_selftest";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    auto record = [&](const std::string& name, bool ok, const std::string& detail) {
        if (ok) ++report.passed;
        else ++report.failed;
        report.cases.push_back({name, ok, detail});
    };

    // 1. SceneGraph
    {
        Scene s;
        s.Clear();
        Entity& parent = s.CreateEntity("Parent", PrimitiveType::Cube);
        parent.transform.position = {3.0f, 5.0f, -2.0f};
        parent.tag = "Hero";
        Entity& child = s.CreateEntity("Child", PrimitiveType::Sphere);
        child.transform.position = {1.0f, 2.0f, 4.0f};
        const bool reparentOk = s.SetParent(child.id, parent.id);
        const bool cycleRejected = !s.SetParent(parent.id, child.id);
        const auto wt = s.ComputeWorldTransform(child.id);
        const bool worldPosOk = std::fabs(wt.position[0] - 4.0f) < 1e-3f &&
                                std::fabs(wt.position[1] - 7.0f) < 1e-3f &&
                                std::fabs(wt.position[2] - 2.0f) < 1e-3f;
        parent.visible = false;
        const bool visOk = !s.IsWorldVisible(child.id);
        const bool tagOk = s.FindEntitiesByTag("Hero").size() == 1;
        s.DeleteEntity(parent.id);
        const bool delOk = s.Entities().empty();
        const bool ok = reparentOk && cycleRejected && worldPosOk && visOk && tagOk && delOk;
        record("SceneGraph", ok, ok ? "parent/cycle/world/vis/tag/delete OK" : "hierarchy invariant failed");
    }

    // 2. SceneSerializerV15 + Prefab
    {
        Scene s;
        s.Clear();
        s.Lighting().grassEnabled = true;
        s.Lighting().grassHeightmapPath = "Data/Assets/hm.png";
        s.Lighting().grassHalfExtent = 48.0f;
        s.Lighting().dayCycleEnabled = true;
        s.Lighting().timeOfDayHours = 17.6f;
        s.Lighting().dayCycleSpeed = 0.35f;
        Entity& lake = s.CreateEntity("Lake", PrimitiveType::Plane);
        lake.material.isWater = true;
        lake.material.waveSpeed = 1.7f;
        lake.spline.enabled = true;
        lake.spline.closedLoop = true;
        lake.spline.points = {{0, 0, 0}, {5, 1, 0}, {5, 0, 5}};
        const std::string scPath = (tmpDir / "v15_rt.piscene").generic_string();
        const std::string pfPath = (tmpDir / "lake.piprefab").generic_string();
        std::string err;
        bool ok = SceneSerializer::SaveToFile(s, scPath, err) && SceneSerializer::SavePrefab(s, lake.id, pfPath, err);
        Scene loaded;
        if (ok) ok = SceneSerializer::LoadFromFile(loaded, scPath, err);
        if (ok) {
            const Entity* e = loaded.FindEntityByName("Lake");
            ok = e && e->material.isWater && std::fabs(e->material.waveSpeed - 1.7f) < 1e-3f &&
                 e->spline.points.size() == 3 && loaded.Lighting().grassEnabled &&
                 loaded.Lighting().dayCycleEnabled && std::fabs(loaded.Lighting().timeOfDayHours - 17.6f) < 1e-3f;
        }
        uint32_t spawnedId = 0;
        if (ok) ok = SceneSerializer::SpawnPrefab(loaded, pfPath, {10, 2, 10}, spawnedId, err) && spawnedId != 0;
        record("SceneSerializerV15", ok, ok ? "v15 roundtrip + prefab spawn OK" : (err.empty() ? "field mismatch" : err));
    }

    // 3. Animator
    {
        AnimationClip clip;
        clip.name = "Rise";
        clip.duration = 2.0f;
        AnimTrack tr;
        tr.property = AnimProperty::PosY;
        tr.keys = {{0.0f, 1.0f, AnimInterp::Linear}, {2.0f, 5.0f, AnimInterp::Linear}};
        clip.tracks.push_back(tr);
        const std::string path = (tmpDir / "rise.pianim").generic_string();
        std::string err;
        bool ok = clip.SaveToFile(path, err);
        AnimationClip loaded;
        if (ok) ok = loaded.LoadFromFileOrPak(path, err);
        if (ok) {
            Scene s; s.Clear();
            Entity& e = s.CreateEntity("Mover", PrimitiveType::Cube);
            e.animation.enabled = true;
            e.animation.clipPath = path;
            e.animation.playOnStart = true;
            AnimationPlayer player;
            player.Start(s);
            for (int step = 0; step < 10; ++step) {
                player.Step(s, 0.1f);
            }
            ok = std::fabs(e.transform.position[1] - 3.0f) < 0.05f;
        }
        record("Animator", ok, ok ? "save/load/Linear eval y=3.0 OK" : (err.empty() ? "bad animated value" : err));
    }

    // 4. MaterialAsset
    {
        MaterialComponent mat = MaterialAsset::CreateDefaultMaterial();
        mat.baseColor = {1.0f, 0.82f, 0.25f};
        mat.metallic = 0.95f;
        mat.roughness = 0.14f;
        const std::string path = (tmpDir / "gold.pimat").generic_string();
        std::string err;
        bool ok = MaterialAsset::SaveToFile(mat, path, err);
        Entity e;
        if (ok) ok = MaterialAsset::ApplyToEntity(e, path, err);
        if (ok) ok = std::fabs(e.material.metallic - 0.95f) < 1e-3f && std::fabs(e.material.baseColor[0] - 1.0f) < 1e-3f;
        record("MaterialAsset", ok, ok ? ".pimat save/apply OK" : (err.empty() ? "apply mismatch" : err));
    }

    // 5. SplineEvaluator & SplineRunner
    {
        Scene s; s.Clear();
        Entity& d = s.CreateEntity("Drone", PrimitiveType::Sphere);
        d.spline.enabled = true;
        d.spline.closedLoop = true;
        d.spline.followInPlay = true;
        d.spline.speed = 10.0f;
        d.spline.points = {{0, 5, 0}, {10, 5, 0}, {10, 5, 10}, {0, 5, 10}};
        const float len = SplineEvaluator::ApproximateLength(d.spline, 10);
        SplineRunner runner;
        runner.Reset();
        runner.Step(s, 0.5f);
        const bool ok = len > 30.0f && (std::fabs(d.transform.position[0]) > 0.5f || std::fabs(d.transform.position[2]) > 0.5f);
        record("SplineEvaluator", ok, ok ? ("closed len=" + std::to_string(len) + " runner moved") : "spline eval/step failed");
    }

    // 6. NavGrid (water + obstacle avoidance)
    {
        Scene s; s.Clear();
        Entity& wall = s.CreateEntity("Wall", PrimitiveType::Cube);
        wall.transform.position = {0.0f, 1.0f, 0.0f};
        wall.transform.scale = {2.0f, 2.0f, 12.0f};
        wall.physics.enabled = true;
        wall.physics.motionType = PhysicsMotionType::Static;
        NavGrid nav;
        NavGridConfig cfg;
        cfg.halfExtent = 20.0f;
        cfg.cellSize = 1.0f;
        cfg.agentRadius = 0.5f;
        std::string err;
        bool ok = nav.Bake(s, cfg, err);
        std::vector<std::array<float, 3>> path;
        if (ok) ok = nav.FindPath({-10.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, path) && path.size() >= 3;
        if (ok) {
            // Confirm smoothed path routes around the wall (must leave |z| < 4 near x == 0)
            bool routedAround = false;
            for (const auto& pt : path) {
                if (std::fabs(pt[2]) > 5.0f) routedAround = true;
            }
            ok = routedAround;
        }
        record("NavGrid", ok, ok ? ("A* waypoints=" + std::to_string(path.size()) + " avoided wall") : (err.empty() ? "path failed or clipped wall" : err));
    }

    // 7. TerrainGenerator
    {
        TerrainParams tp;
        tp.name = "TestT";
        tp.sizeX = tp.sizeZ = 32.0f;
        tp.resolution = 16;
        tp.maxHeight = 8.0f;
        TerrainResult tr;
        std::string err;
        bool ok = TerrainGenerator::GenerateAndSave(tp, (tmpDir / "terrain").generic_string(), tr, err);
        if (ok) ok = tr.vertexCount == 17u * 17u && fs::exists(tr.meshObjPath) && fs::exists(tr.albedoPngPath) && fs::exists(tr.heightmapPngPath);
        record("TerrainGenerator", ok, ok ? "OBJ + albedo + heightmap OK" : err);
    }

    // 8. PbrTextureGenerator
    {
        PbrTextureResult pr;
        std::string err;
        bool ok = PbrTextureGenerator::GenerateSet(PbrTexturePreset::Brick, "TestBrick", (tmpDir / "pbr").generic_string(), 64, 7, pr, err);
        if (ok) ok = fs::exists(pr.albedoPath) && fs::exists(pr.normalPath) && fs::exists(pr.roughnessPath) && fs::exists(pr.aoPath) && fs::exists(pr.pimatPath);
        record("PbrTextureGenerator", ok, ok ? "4 maps + .pimat OK" : err);
    }

    // 9. TimeOfDay
    {
        LightingSettings l;
        l.timeOfDayHours = 13.0f; TimeOfDay::ApplyToLighting(l); const float noonInt = l.sunIntensity;
        l.timeOfDayHours = 17.8f; TimeOfDay::ApplyToLighting(l); const float sunsetRed = l.sunColor[0] - l.sunColor[2];
        l.timeOfDayHours = 23.0f; TimeOfDay::ApplyToLighting(l); const float nightInt = l.sunIntensity;
        const bool ok = noonInt > 2.5f && sunsetRed > 0.5f && nightInt < 1.0f && nightInt > 0.3f;
        record("TimeOfDay", ok, ok ? "noon/sunset/night curve OK" : "invalid lighting progression");
    }

    // 10. Blueprint + Lua 5.4.7 VM execution
    {
        BlueprintGraph bp;
        bp.name = "SelfTestBP";
        const uint32_t nStart = bp.AddNode("Event.OnStart", 0, 0);
        const uint32_t nWave  = bp.AddNode("Math.SinWave", 0, 100);
        const uint32_t nTod   = bp.AddNode("Time.GetTimeOfDay", 0, 200);
        const uint32_t nSetT  = bp.AddNode("Time.SetTimeOfDay", 220, 0);
        const uint32_t nShake = bp.AddNode("Camera.Shake", 440, 0);
        bp.AddLink(nStart, "Exec", nSetT, "Exec");
        bp.AddLink(nTod, "Hours", nSetT, "Hours");
        bp.AddLink(nSetT, "Exec", nShake, "Exec");
        bp.AddLink(nWave, "Value", nShake, "Intensity");

        const BlueprintCompileResult compiled = bp.CompileToLua();
        bool ok = compiled.errors.empty();
        std::string err = compiled.errors.empty() ? "" : compiled.errors.front();
        Scene s; s.Clear();
        NavGrid nav;
        ScriptEngine se;
        se.SetNavGrid(&nav);
        se.BindContext(&s, nullptr, nullptr);
        if (ok) ok = se.InitializeLua(err);
        if (ok) ok = se.ExecuteLuaString(compiled.luaCode, err);
        if (ok) se.CallLuaOnStart();
        record("BlueprintAndLua", ok, ok ? "BP->Lua compile & VM run OK" : err);
    }

    // 11. TerrainSculptor
    {
        TerrainParams tp;
        tp.name = "SculptTest";
        tp.sizeX = tp.sizeZ = 32.0f;
        tp.resolution = 16;
        tp.maxHeight = 12.0f;
        TerrainResult tr;
        std::string err;
        bool ok = TerrainGenerator::GenerateAndSave(tp, (tmpDir / "sculpt").generic_string(), tr, err);
        float beforeCenter = 0.0f;
        float afterCenter = 0.0f;
        if (ok) {
            std::array<float, 3> hitBefore{};
            ok = TerrainSculptor::RaycastHeightmap(tr.heightmapPngPath, 16.0f, 0.0f, 12.0f,
                {0.0f, 50.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, hitBefore);
            beforeCenter = hitBefore[1];
        }
        if (ok) {
            TerrainSculptConfig cfg;
            cfg.objPath = tr.meshObjPath;
            cfg.albedoPath = tr.albedoPngPath;
            cfg.heightmapPath = tr.heightmapPngPath;
            cfg.halfExtent = 16.0f;
            cfg.minY = 0.0f;
            cfg.maxY = 12.0f;
            cfg.waterLevel = 2.0f;
            cfg.meshResolution = 16;
            SculptStroke st;
            st.mode = SculptBrushMode::Raise;
            st.worldX = 0.0f;
            st.worldZ = 0.0f;
            st.radius = 12.0f;
            st.strength = 6.0f;
            ok = TerrainSculptor::ApplyStrokes(cfg, {st}, err);
        }
        if (ok) {
            std::array<float, 3> hitAfter{};
            ok = TerrainSculptor::RaycastHeightmap(tr.heightmapPngPath, 16.0f, 0.0f, 12.0f,
                {0.0f, 50.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, hitAfter);
            afterCenter = hitAfter[1];
            ok = ok && (afterCenter > beforeCenter + 0.5f) &&
                 fs::exists(tr.meshObjPath) && fs::file_size(tr.meshObjPath) > 500 &&
                 fs::exists(tr.albedoPngPath) && fs::file_size(tr.albedoPngPath) > 100;
        }
        record("TerrainSculptor", ok, ok ? ("centerY " + std::to_string(beforeCenter) + "->" + std::to_string(afterCenter) + " OK") : (err.empty() ? "height did not raise" : err));
    }

    // 12. SceneV16UiCanvas (save/load roundtrip + Lua UI mutation)
    {
        Scene s; s.Clear();
        Entity& bar = s.CreateEntity("HealthBar", PrimitiveType::Empty);
        bar.ui.enabled = true;
        bar.ui.type = UiElementType::ProgressBar;
        bar.ui.x = 0.05f;
        bar.ui.y = 0.88f;
        bar.ui.width = 0.25f;
        bar.ui.height = 0.04f;
        bar.ui.text = "HP 80%";
        bar.ui.value = 0.8f;
        bar.ui.fontScale = 0.9f;
        bar.ui.accentColor = {0.2f, 0.85f, 0.45f, 1.0f};
        const std::string scPath = (tmpDir / "v16_ui.piscene").generic_string();
        std::string err;
        bool ok = SceneSerializer::SaveToFile(s, scPath, err);
        Scene loaded;
        if (ok) ok = SceneSerializer::LoadFromFile(loaded, scPath, err);
        if (ok) {
            const Entity* e = loaded.FindEntityByName("HealthBar");
            ok = e && e->ui.enabled && e->ui.type == UiElementType::ProgressBar &&
                 std::fabs(e->ui.value - 0.8f) < 1e-3f && e->ui.text == "HP 80%" &&
                 std::fabs(e->ui.y - 0.88f) < 1e-3f;
        }
        if (ok) {
            ScriptEngine se;
            se.BindContext(&loaded, nullptr, nullptr);
            ok = se.InitializeLua(err) &&
                 se.ExecuteLuaString("ui_set_text('HealthBar', 'HP 42%'); ui_set_value('HealthBar', 0.42)", err);
            if (ok) {
                const Entity* e = loaded.FindEntityByName("HealthBar");
                ok = e && e->ui.text == "HP 42%" && std::fabs(e->ui.value - 0.42f) < 1e-3f;
            }
        }
        record("SceneV16UiCanvas", ok, ok ? "v16 UI roundtrip + Lua ui_set_* OK" : (err.empty() ? "UI mismatch" : err));
    }

    // 13. SplineMeshGenerator (Road & Bridge OBJ + albedo + ModelLoader roundtrip)
    {
        SplineComponent sp;
        sp.enabled = true;
        sp.points = {{0.0f, 2.0f, 0.0f}, {12.0f, 4.0f, 2.0f}, {24.0f, 3.0f, 12.0f}, {36.0f, 2.0f, 14.0f}};
        std::string err;
        SplineMeshParams rp; rp.name = "TestRoad"; rp.profile = SplineMeshProfile::Road; rp.width = 5.0f; rp.conformToTerrain = false;
        SplineMeshResult rr;
        bool ok = SplineMeshGenerator::GenerateAndSave(sp, rp, (tmpDir / "spline_mesh").generic_string(), rr, err);
        if (ok) {
            MeshData md;
            ok = rr.vertexCount > 40 && rr.triangleCount > 40 &&
                 fs::exists(rr.meshObjPath) && fs::exists(rr.albedoPngPath) &&
                 ModelLoader::LoadFromFile(rr.meshObjPath, md, err) && md.indices.size() >= 120;
        }
        if (ok) {
            SplineMeshParams bp; bp.name = "TestBridge"; bp.profile = SplineMeshProfile::Bridge; bp.width = 4.5f; bp.conformToTerrain = false;
            SplineMeshResult br;
            ok = SplineMeshGenerator::GenerateAndSave(sp, bp, (tmpDir / "spline_mesh").generic_string(), br, err) &&
                 br.vertexCount > 100 && fs::exists(br.meshObjPath) && fs::exists(br.albedoPngPath);
        }
        record("SplineMeshGenerator", ok, ok ? ("road verts=" + std::to_string(rr.vertexCount) + " bridge OK") : err);
    }

    // 14. OpenUsdSdkRoundtrip (.usda ASCII + .usdc Crate + UsdUVTexture + UsdLux roundtrip)
    {
        std::string err;
        bool ok = UsdLoader::IsAvailable();
        const std::string ver = UsdLoader::GetSdkVersion();
        if (!ok) {
            err = "OpenUSD SDK bridge unavailable";
        } else {
            Scene s; s.Clear();
            Entity& sun = s.CreateEntity("SunLight", PrimitiveType::Empty);
            sun.light.enabled = true;
            sun.light.type = LightType::Directional;
            sun.light.intensity = 2.8f;
            sun.transform.rotationDeg = {45.0f, 35.0f, 0.0f};
            Entity& c = s.CreateEntity("UsdCube", PrimitiveType::Cube);
            c.transform.position = {0.0f, 1.0f, 0.0f};
            c.material.baseColor = {0.9f, 0.4f, 0.2f};
            c.material.texturePath = "C:/fake/brick_albedo.png";
            Entity& sp = s.CreateEntity("UsdSphere", PrimitiveType::Sphere);
            sp.transform.position = {3.0f, 1.5f, 0.0f};
            sp.material.metallic = 0.8f;

            const std::string usdaPath = (tmpDir / "test_stage.usda").generic_string();
            const std::string usdcPath = (tmpDir / "test_stage.usdc").generic_string();
            ok = UsdLoader::ExportSceneToUsd(s, usdaPath, err) &&
                 UsdLoader::ExportSceneToUsd(s, usdcPath, err) &&
                 fs::exists(usdaPath) && fs::exists(usdcPath);
            if (ok) {
                Scene reimp; reimp.Clear();
                uint32_t created = 0;
                ok = UsdLoader::ImportStageIntoScene(usdcPath, reimp, (tmpDir / "usd_imp").generic_string(), created, err);
                const Entity* impCube = reimp.FindEntityByName("UsdCube");
                const Entity* impSun = reimp.FindEntityByName("SunLight");
                ok = ok && created >= 3 && impCube && impCube->material.texturePath == "C:/fake/brick_albedo.png" &&
                     impSun && impSun->light.enabled && impSun->light.type == LightType::Directional;
            }
        }
        record("OpenUsdSdkRoundtrip", ok, ok ? (ver + " .usda+.usdc+tex+light OK") : err);
    }

    // 15. BuildingGenerator (AlpineCabin + Watchtower OBJ/atlas + ModelLoader)
    {
        std::string err;
        BuildingParams cp; cp.name = "TestCabin"; cp.style = BuildingStyle::AlpineCabin;
        BuildingResult cr;
        bool ok = BuildingGenerator::GenerateAndSave(cp, (tmpDir / "buildings").generic_string(), cr, err);
        if (ok) {
            MeshData md;
            ok = cr.vertexCount > 80 && fs::exists(cr.meshObjPath) && fs::exists(cr.albedoPngPath) &&
                 ModelLoader::LoadFromFile(cr.meshObjPath, md, err) && md.indices.size() > 120;
        }
        if (ok) {
            BuildingParams wp; wp.name = "TestTower"; wp.style = BuildingStyle::Watchtower;
            BuildingResult wr;
            ok = BuildingGenerator::GenerateAndSave(wp, (tmpDir / "buildings").generic_string(), wr, err) &&
                 wr.vertexCount > 80 && fs::exists(wr.meshObjPath) && fs::exists(wr.albedoPngPath);
        }
        record("BuildingGenerator", ok, ok ? ("cabin verts=" + std::to_string(cr.vertexCount) + " tower OK") : err);
    }

    // 16. ConsoleVarsAndScalability (CVars, clamp, presets, REPL dispatch, stat provider, Lua bindings)
    {
        auto& cv = ConsoleVars::Instance();
        const float origFxaa = cv.GetFloat("r.fxaa", 1.0f);
        const float origPanini = cv.GetFloat("r.panini", 0.0f);
        const float origPct = cv.GetFloat("r.screenpercentage", 100.0f);
        const int origScal = cv.GetInt("r.scalability", 2);

        std::string resp;
        bool ok = cv.ExecuteCommand("help", resp) && resp.find("cvar list") != std::string::npos;
        ok = ok && cv.ExecuteCommand("cvar list", resp) && resp.find("r.fxaa") != std::string::npos && resp.find("r.panini") != std::string::npos;
        ok = ok && cv.ExecuteCommand("r.panini 0.45", resp) && std::fabs(cv.GetFloat("r.panini") - 0.45f) < 1e-3f;
        cv.SetFloat("r.screenpercentage", 12.0f);
        ok = ok && std::fabs(cv.GetFloat("r.screenpercentage") - 50.0f) < 1e-3f; // clamped to min 50
        ok = ok && cv.ApplyScalabilityPreset(0, &resp) && !cv.GetBool("r.shadows", true) && std::fabs(cv.GetFloat("r.screenpercentage") - 70.0f) < 1e-3f;
        ok = ok && cv.ApplyScalabilityPreset(4, &resp) && cv.GetBool("r.autoexposure", false) && cv.GetBool("r.fxaa", false);
        ok = ok && !cv.ExecuteCommand("local x = 1 + 2", resp); // falls through to Lua

        auto prevStatProvider = cv.GetStatProvider();
        cv.SetStatProvider([](const std::string& kind) -> std::string {
            return (kind == "fps") ? "FPS: 60.0 (16.67 ms)" : "";
        });
        ok = ok && cv.ExecuteCommand("stat fps", resp) && resp.find("60.0") != std::string::npos;
        cv.SetStatProvider(std::move(prevStatProvider));

        std::string err;
        ScriptEngine se;
        if (ok && se.InitializeLua(err)) {
            ok = se.ExecuteLuaString("cvar_set('r.panini', 0.25); assert(math.abs(cvar_get('r.panini') - 0.25) < 0.01)", err);
        }

        // Restore original CVar state
        cv.ApplyScalabilityPreset(origScal);
        cv.SetFloat("r.fxaa", origFxaa);
        cv.SetFloat("r.panini", origPanini);
        cv.SetFloat("r.screenpercentage", origPct);

        record("ConsoleVarsAndScalability", ok, ok ? "CVars, clamp, Low..Cinematic, stat, Lua OK" : (err.empty() ? "CVar check failed" : err));
    }

    // 17. SaveGameSystem (.pisave roundtrip + entity transform snapshot + Lua API)
    {
        const std::string prevDir = SaveGame::GetSavesDirectory();
        SaveGame::SetOverrideDirectory((tmpDir / "saves").generic_string());
        Scene s; s.Clear();
        Entity& hero = s.CreateEntity("Hero", PrimitiveType::Capsule);
        hero.transform.position = {4.0f, 2.5f, -7.0f};
        SaveGame sg;
        sg.SetNumber("score", 1250.5);
        sg.SetString("playerName", "Pilot Zero");
        sg.SetBool("hardMode", true);
        sg.SetVec3("checkpoint", {12.0f, 3.0f, -5.0f});
        sg.CaptureEntityTransforms(s);
        std::string err;
        bool ok = sg.SaveSlot("test_slot", err) && SaveGame::SlotExists("test_slot");
        SaveGame loaded;
        if (ok) ok = loaded.LoadSlot("test_slot", err);
        hero.transform.position = {0.0f, 0.0f, 0.0f};
        if (ok) {
            const auto cp = loaded.GetVec3("checkpoint");
            ok = std::fabs(loaded.GetNumber("score") - 1250.5) < 1e-3 &&
                 loaded.GetString("playerName") == "Pilot Zero" &&
                 loaded.GetBool("hardMode") &&
                 std::fabs(cp[0] - 12.0f) < 1e-3f &&
                 loaded.ApplyEntityTransforms(s) == 1 &&
                 std::fabs(hero.transform.position[0] - 4.0f) < 1e-3f;
        }
        if (ok) {
            ScriptEngine se;
            se.SetSaveGame(&loaded);
            ok = se.InitializeLua(err) &&
                 se.ExecuteLuaString("save_set_number('coins', 77); save_write('lua_slot'); save_set_number('coins', 0); assert(save_load('lua_slot')); assert(save_get_number('coins') == 77)", err);
        }
        SaveGame::DeleteSlot("test_slot");
        SaveGame::DeleteSlot("lua_slot");
        SaveGame::SetOverrideDirectory(prevDir == (tmpDir / "saves").generic_string() ? "" : prevDir);
        record("SaveGameSystem", ok, ok ? "KV + entity snapshot + Lua save_* OK" : err);
    }

    // 18. EnhancedInputSystem (contexts, priority, modifiers, triggers, Axis2D)
    {
        InputSystem raw;
        EnhancedInputManager eim;
        eim.BindKey("Combat", "Fire", KeyCode::Space, InputActionType::Digital, InputTriggerType::Pressed);
        eim.AddOrGetContext("Combat", 10);
        raw.FeedKey(KeyCode::W, true);
        raw.FeedKey(KeyCode::D, true);
        raw.FeedKey(KeyCode::Space, true);
        eim.Evaluate(raw, 0.016f);
        const auto mv = eim.GetAxis2D("Move");
        const bool frame1Ok = std::fabs(mv[0] - 1.0f) < 1e-3f &&
                              std::fabs(mv[1] - 1.0f) < 1e-3f &&
                              eim.IsActionTriggered("Fire") &&
                              eim.IsActionTriggered("Jump");
        // Second frame holding Space: Pressed trigger must NOT re-fire!
        eim.Evaluate(raw, 0.016f);
        const bool frame2Ok = !eim.IsActionTriggered("Fire") && eim.IsActionDown("Fire");
        eim.SetContextEnabled("DefaultMovement", false);
        eim.Evaluate(raw, 0.016f);
        const bool disableOk = std::fabs(eim.GetAxis2D("Move")[0]) < 1e-3f;
        const bool ok = frame1Ok && frame2Ok && disableOk;
        record("EnhancedInputSystem", ok, ok ? "Axis2D + Pressed trigger + context enable OK" : "enhanced input eval failed");
    }

    // 19. AiPerceptionAndBehaviorTree (Sight cone, Hearing noise, Callback, BT Sequence/Selector)
    {
        Scene s; s.Clear();
        Entity& guard = s.CreateEntity("Guard", PrimitiveType::Capsule);
        guard.transform.position = {0.0f, 0.0f, 0.0f};
        guard.transform.rotationDeg = {0.0f, 0.0f, 0.0f}; // faces +Z
        guard.ai.enabled = true;
        guard.ai.sightRange = 15.0f;
        guard.ai.sightHalfAngleDeg = 45.0f;
        guard.ai.hearingRange = 10.0f;
        guard.ai.behaviorMode = AiBehaviorMode::BehaviorTree;
        guard.ai.teamId = 1;

        Entity& player = s.CreateEntity("Player", PrimitiveType::Capsule);
        player.transform.position = {0.0f, 0.0f, 8.0f}; // straight ahead in sight cone
        player.ai.isStimulusSource = true;
        player.ai.teamId = 2;

        AiSystem ai;
        bool callbackFired = false;
        ai.SetPerceptionCallback([&](uint32_t oid, const AiPerceptionRecord& rec) {
            if (oid == guard.id && rec.perceived && rec.targetId == player.id) callbackFired = true;
        });

        bool btActed = false;
        auto root = std::make_shared<BTSelector>("GuardRoot");
        auto chaseSeq = std::make_shared<BTSequence>("ChaseSeq");
        chaseSeq->AddChild(std::make_shared<BTCondition>("HasTarget", [](BTContext& c) {
            return c.blackboard && c.blackboard->GetBool("HasTarget");
        }));
        chaseSeq->AddChild(std::make_shared<BTAction>("AlertAction", [&](BTContext&) {
            btActed = true;
            return BTStatus::Success;
        }));
        root->AddChild(chaseSeq);
        ai.SetBehaviorTree(guard.id, root);

        ai.Step(s, nullptr, 0.016f);
        const bool sightOk = callbackFired && btActed && ai.GetPerceivedTarget(guard.id) == player.id;

        // Move player behind guard (out of sight), emit noise -> hearing detects it
        player.transform.position = {0.0f, 0.0f, -6.0f};
        ai.Step(s, nullptr, 0.016f);
        const bool lostSightOk = (ai.GetPerceivedTarget(guard.id) == 0);
        ai.EmitNoise({0.0f, 0.0f, -6.0f}, 8.0f, player.id, 1.0f);
        ai.Step(s, nullptr, 0.016f);
        const bool hearOk = (ai.GetPerceivedTarget(guard.id) == player.id);

        const bool ok = sightOk && lostSightOk && hearOk;
        record("AiPerceptionAndBehaviorTree", ok, ok ? "Sight cone + BT + Hearing noise OK" : "AI perception failed");
    }

    // 20. TerrainHydraulicErosion (hydraulic droplets + thermal talus slumping)
    {
        TerrainParams tp;
        tp.name = "ErodeTest";
        tp.sizeX = tp.sizeZ = 32.0f;
        tp.resolution = 24;
        tp.maxHeight = 16.0f;
        TerrainResult tr;
        std::string err;
        bool ok = TerrainGenerator::GenerateAndSave(tp, (tmpDir / "erode").generic_string(), tr, err);
        TerrainSculptConfig cfg;
        cfg.objPath = tr.meshObjPath;
        cfg.albedoPath = tr.albedoPngPath;
        cfg.heightmapPath = tr.heightmapPngPath;
        cfg.halfExtent = 16.0f;
        cfg.minY = 0.0f;
        cfg.maxY = 16.0f;
        cfg.waterLevel = 2.0f;
        cfg.meshResolution = 24;
        ImageRGBA beforeImg, afterImg;
        if (ok) ok = ImageIO::LoadPng(tr.heightmapPngPath, beforeImg, err);
        if (ok) ok = TerrainSculptor::ApplyHydraulicErosion(cfg, 1800, 0.35f, 4.0f, 0.3f, 0.3f, 0.02f, 42u, err);
        if (ok) ok = TerrainSculptor::ApplyThermalErosion(cfg, 6, 0.35f, 0.25f, err);
        if (ok) ok = ImageIO::LoadPng(tr.heightmapPngPath, afterImg, err);
        int changedPx = 0;
        if (ok && beforeImg.pixels.size() == afterImg.pixels.size()) {
            for (size_t i = 0; i < beforeImg.pixels.size(); i += 4) {
                if (beforeImg.pixels[i] != afterImg.pixels[i]) ++changedPx;
            }
        }
        ok = ok && changedPx > 10 && fs::exists(tr.meshObjPath);
        record("TerrainHydraulicErosion", ok, ok ? ("eroded px=" + std::to_string(changedPx) + " OK") : (err.empty() ? "no erosion change" : err));
    }

    // 21. AudioSubmixAndDsp (Bus volumes, reverb mix, low-pass Hz clamping + optional DSP graph check)
    {
        AudioEngine ae;
        ae.SetBusVolume(AudioBus::Music, 0.55f);
        ae.SetBusVolume(AudioBus::SFX, 0.75f);
        ae.SetBusVolume(AudioBus::Ambient, 0.40f);
        ae.SetReverbMix(0.62f);
        ae.SetLowPassHz(3200.0f);
        bool ok = std::fabs(ae.GetBusVolume(AudioBus::Music) - 0.55f) < 1e-3f &&
                  std::fabs(ae.GetBusVolume(AudioBus::SFX) - 0.75f) < 1e-3f &&
                  std::fabs(ae.GetBusVolume(AudioBus::Ambient) - 0.40f) < 1e-3f &&
                  std::fabs(ae.GetReverbMix() - 0.62f) < 1e-3f &&
                  std::fabs(ae.GetLowPassHz() - 3200.0f) < 1.0f;
        ae.SetLowPassHz(50.0f);
        ok = ok && std::fabs(ae.GetLowPassHz() - 200.0f) < 1.0f; // clamped >= 200 Hz
        ae.SetReverbMix(5.0f);
        ok = ok && std::fabs(ae.GetReverbMix() - 1.0f) < 1e-3f;   // clamped <= 1.0
        std::string initErr;
        if (ae.Initialize(initErr)) {
            ok = ok && ae.IsDspGraphReady();
            ae.Shutdown();
        }
        record("AudioSubmixAndDsp", ok, ok ? "Music/SFX/Ambient + Reverb + LPF DSP OK" : "audio DSP param mismatch");
    }

    // 22. Paper2DSpriteV17 (Scene v17 roundtrip for AI, Audio DSP & SpriteComponent)
    {
        Scene s; s.Clear();
        Entity& sp = s.CreateEntity("HeroSprite", PrimitiveType::Empty);
        sp.sprite.enabled = true;
        sp.sprite.texturePath = "C:/fake/sheet.png";
        sp.sprite.cols = 4;
        sp.sprite.rows = 2;
        sp.sprite.fps = 12.0f;
        sp.sprite.frame = 3;
        sp.sprite.billboard = true;
        sp.sprite.width = 3.5f;
        sp.sprite.height = 4.2f;
        sp.sprite.playing = false;
        sp.ai.enabled = true;
        sp.ai.sightRange = 24.0f;
        sp.ai.behaviorMode = AiBehaviorMode::BehaviorTree;
        sp.audio.bus = AudioBus::Music;
        sp.audio.isReverbVolume = true;
        sp.audio.reverbMix = 0.7f;
        sp.audio.lowPassHz = 1800.0f;

        const std::string p17 = (tmpDir / "v17_rt.piscene").generic_string();
        std::string err;
        bool ok = SceneSerializer::SaveToFile(s, p17, err);
        Scene loaded;
        if (ok) ok = SceneSerializer::LoadFromFile(loaded, p17, err);
        const Entity* e = loaded.FindEntityByName("HeroSprite");
        ok = ok && e && e->sprite.enabled && e->sprite.cols == 4 && e->sprite.rows == 2 &&
             e->sprite.frame == 3 && !e->sprite.playing && std::fabs(e->sprite.width - 3.5f) < 1e-3f &&
             e->ai.enabled && std::fabs(e->ai.sightRange - 24.0f) < 1e-3f &&
             e->ai.behaviorMode == AiBehaviorMode::BehaviorTree &&
             e->audio.bus == AudioBus::Music && e->audio.isReverbVolume &&
             std::fabs(e->audio.reverbMix - 0.7f) < 1e-3f;
        record("Paper2DSpriteV17", ok, ok ? "v17 AI+AudioDSP+Sprite roundtrip OK" : (err.empty() ? "v17 field mismatch" : err));
    }

    // 23. MovieRenderQueue (deterministic fixed-timestep frame sequencing)
    {
        Scene s; s.Clear();
        Entity& mover = s.CreateEntity("MrqMover", PrimitiveType::Cube);
        AnimationClip clip;
        clip.name = "Slide";
        clip.duration = 1.0f;
        AnimTrack tr;
        tr.property = AnimProperty::PosX;
        tr.keys = {{0.0f, 0.0f, AnimInterp::Linear}, {1.0f, 10.0f, AnimInterp::Linear}};
        clip.tracks.push_back(tr);
        const std::string clipPath = (tmpDir / "mrq.pianim").generic_string();
        std::string err;
        bool ok = clip.SaveToFile(clipPath, err);
        mover.animation.enabled = true;
        mover.animation.clipPath = clipPath;
        mover.animation.playOnStart = true;

        MovieRenderConfig cfg;
        cfg.outputDir = (tmpDir / "mrq_frames").generic_string();
        cfg.fps = 10.0f;
        cfg.durationSec = 0.5f;
        cfg.advanceTimeOfDay = false;
        MovieRenderResult res;
        float lastX = 0.0f;
        if (ok) {
            ok = MovieRenderQueue::Run(s, cfg, [&](const std::string& path, uint32_t, float, std::string&) {
                lastX = mover.transform.position[0];
                std::ofstream f(path, std::ios::binary);
                f << "PNG";
                return f.good();
            }, res, err);
        }
        ok = ok && res.framesRendered == 5 && lastX > 3.5f && fs::exists(res.outputFiles.back());
        record("MovieRenderQueue", ok, ok ? ("frames=" + std::to_string(res.framesRendered) + " finalX=" + std::to_string(lastX)) : err);
    }

    // 24. UdpNetDriverReplicationAndRpc (real loopback 127.0.0.1 UDP host+client)
    {
        Scene srvScene; srvScene.Clear();
        Entity& srvActor = srvScene.CreateEntity("NetPlayer", PrimitiveType::Capsule);
        srvActor.tag = "Net";
        srvActor.transform.position = {7.5f, 1.0f, -3.25f};

        Scene cliScene; cliScene.Clear();
        Entity& cliActor = cliScene.CreateEntity("NetPlayer", PrimitiveType::Capsule);
        cliActor.tag = "Net";
        cliActor.transform.position = {0.0f, 0.0f, 0.0f};

        NetDriver server, client;
        std::string err;
        bool repNotified = false;
        bool rpcReceived = false;
        client.SetRepNotifyCallback([&](uint32_t, const std::array<float, 3>& pos, const std::array<float, 3>&) {
            if (std::fabs(pos[0] - 7.5f) < 1e-2f) repNotified = true;
        });
        server.SetRpcCallback([&](RpcMode mode, const std::string& name, const std::string& payload, uint32_t) {
            if (mode == RpcMode::Server && name == "Ping" && payload == "hi") rpcReceived = true;
        });

        bool ok = server.Host(0, err);
        if (ok) ok = client.Connect("127.0.0.1", server.LocalPort(), err);
        if (ok) {
            bool sentRpc = false;
            for (int tick = 0; tick < 30; ++tick) {
                server.Poll(srvScene, 0.05f);
                client.Poll(cliScene, 0.05f);
                if (client.IsConnected() && !sentRpc) {
                    sentRpc = client.SendRpc(RpcMode::Server, "Ping", "hi");
                }
                if (client.IsConnected() && repNotified && rpcReceived) break;
            }
            ok = client.IsConnected() && server.PeerCount() == 1 && repNotified && rpcReceived &&
                 std::fabs(cliActor.transform.position[0] - 7.5f) < 1e-2f;
        }
        client.Disconnect();
        server.Disconnect();
        record("UdpNetDriverReplicationAndRpc", ok, ok ? "127.0.0.1 UDP connect+repl+RepNotify+RPC OK" : (err.empty() ? "UDP loopback mismatch" : err));
    }

    // 25. AsyncTaskQueueAndMsaa (worker thread offload, FIFO order, live busy snapshot)
    {
        AsyncTaskQueue q;
        const std::thread::id callerTid = std::this_thread::get_id();
        std::atomic<bool> ranOffMain{false};
        std::vector<int> order;
        std::mutex ordMtx;

        q.Submit("TaskOne", [&]() {
            if (std::this_thread::get_id() != callerTid) ranOffMain = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            std::lock_guard<std::mutex> lk(ordMtx);
            order.push_back(1);
        });
        q.Submit("TaskTwo", [&]() {
            std::lock_guard<std::mutex> lk(ordMtx);
            order.push_back(2);
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(35));
        const AsyncBusySnapshot snap = q.Snapshot();
        q.WaitIdle();
        q.Shutdown();

        const bool ok = ranOffMain.load() &&
                        snap.busy &&
                        snap.elapsedSec > 0.01 &&
                        snap.taskName == "TaskOne" &&
                        snap.queuedCount >= 1 &&
                        order.size() == 2 && order[0] == 1 && order[1] == 2 &&
                        !q.IsBusy();
        record("AsyncTaskQueueAndMsaa", ok, ok ? "worker thread + FIFO + live Busy snapshot OK" : "async task queue check failed");
    }

    // 26. SceneLookupIndexAndFastObj (O(1) Scene::FindEntity across 1000 entities + fast pointer OBJ parser)
    {
        Scene s;
        s.Clear();
        std::vector<uint32_t> ids;
        ids.reserve(1000);
        for (int i = 0; i < 1000; ++i) {
            Entity& e = s.CreateEntity("E_" + std::to_string(i), PrimitiveType::Cube);
            ids.push_back(e.id);
        }
        bool lookupOk = (s.FindEntity(ids[0]) != nullptr) && (s.FindEntity(ids[500]) != nullptr) &&
                        (s.FindEntity(ids[999]) != nullptr) && (s.FindEntity(999999u) == nullptr);
        if (lookupOk) {
            Entity* dup = s.DuplicateEntity(ids[250]);
            lookupOk = (dup != nullptr) && (s.FindEntity(dup->id) == dup);
        }
        if (lookupOk) {
            s.DeleteEntity(ids[100]);
            lookupOk = (s.FindEntity(ids[100]) == nullptr) && (s.FindEntity(ids[999]) != nullptr);
        }
        if (lookupOk) {
            Scene copy;
            copy.ReplaceContents(s.Entities(), s.NextId(), s.Lighting(), s.Physics());
            lookupOk = (copy.FindEntity(ids[999]) != nullptr) && (copy.FindEntity(ids[100]) == nullptr);
        }

        // Fast OBJ parser: quad, negative indices, v/vt/vn, v//vn, RH->LH flip
        const fs::path objPath = tmpDir / "fast_obj_test.obj";
        {
            std::ofstream out(objPath);
            out << "# Fast OBJ test\n"
                << "v 0 0 0\n"
                << "v 1 0 0\n"
                << "v 1 1 0\n"
                << "v 0 1 2\n"
                << "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                << "vn 0 0 1\n"
                << "f 1/1/1 2/2/1 3/3/1 4/4/1\n"
                << "f -4//-1 -3//-1 -2//-1\n";
        }
        MeshData mesh;
        std::string objErr;
        const bool objOk = ModelLoader::LoadObj(objPath.generic_string(), mesh, objErr) &&
                           mesh.vertices.size() == 7 &&
                           mesh.indices.size() == 9 &&
                           std::fabs(mesh.vertices[3].position[2] + 2.0f) < 1e-4f && // RH z=2 -> LH z=-2
                           std::fabs(mesh.vertices[0].normal[2] + 1.0f) < 1e-4f;     // RH nz=1 -> LH nz=-1
        const bool ok = lookupOk && objOk;
        record("SceneLookupIndexAndFastObj", ok, ok ? "O(1) id index (1000 ents) + fast OBJ parser OK" : (objErr.empty() ? "lookup/OBJ mismatch" : objErr));
    }

    // 27. CinematicCameraPathAndMp4Encoder (Catmull-Rom .picam round-trip + native Media Foundation H.264 .mp4)
    {
        CameraPath cp;
        cp.name = "TestFlythrough";
        cp.lookMode = CameraLookMode::PathTangent;
        cp.easeInOut = true;
        cp.durationSec = 2.0f;
        cp.keyframes = {
            {{0.0f, 2.0f, -10.0f}, {0.0f, 1.0f, 0.0f}, 50.0f},
            {{6.0f, 4.0f,  -4.0f}, {0.0f, 1.0f, 0.0f}, 55.0f},
            {{6.0f, 3.0f,   6.0f}, {0.0f, 1.0f, 0.0f}, 60.0f},
            {{0.0f, 5.0f,  10.0f}, {0.0f, 1.0f, 0.0f}, 52.0f},
        };
        std::array<float, 3> pMid{}, tMid{};
        float fovMid = 0.0f;
        bool ok = cp.Evaluate(0.5f, nullptr, pMid, tMid, fovMid) &&
                  std::fabs(pMid[0] - 6.0f) < 1.5f && fovMid >= 50.0f && fovMid <= 65.0f &&
                  cp.SampleCurve(8).size() == 25;

        const std::string picamPath = (tmpDir / "test_fly.picam").generic_string();
        std::string err;
        CameraPath loaded;
        if (ok) ok = cp.SaveToFile(picamPath, err) && loaded.LoadFromFile(picamPath, err) && loaded.keyframes.size() == 4;

        const fs::path mp4Path = tmpDir / "test_clip.mp4";
        if (ok) {
            constexpr uint32_t W = 320, H = 180;
            VideoEncoder enc;
            VideoEncodeConfig vc{mp4Path.generic_string(), W, H, 24, 2000000};
            ok = enc.Begin(vc, err);
            std::vector<uint8_t> rgba(static_cast<size_t>(W) * H * 4u, 255u);
            for (uint32_t f = 0; ok && f < 12; ++f) {
                for (uint32_t y = 0; y < H; ++y) {
                    for (uint32_t x = 0; x < W; ++x) {
                        const size_t idx = (static_cast<size_t>(y) * W + x) * 4u;
                        rgba[idx + 0] = static_cast<uint8_t>((x + f * 12) & 255);
                        rgba[idx + 1] = static_cast<uint8_t>((y + f * 8) & 255);
                        rgba[idx + 2] = static_cast<uint8_t>((f * 20) & 255);
                        rgba[idx + 3] = 255;
                    }
                }
                ok = enc.WriteFrameRgba(rgba.data(), W, H, err);
            }
            if (ok) ok = enc.Finish(err);
            else enc.Abort();
        }
        if (ok) {
            ok = fs::exists(mp4Path, ec) && fs::file_size(mp4Path, ec) > 2048;
            if (ok) {
                std::ifstream fin(mp4Path, std::ios::binary);
                char hdr[12]{};
                fin.read(hdr, 12);
                ok = (hdr[4] == 'f' && hdr[5] == 't' && hdr[6] == 'y' && hdr[7] == 'p');
            }
        }
        record("CinematicCameraPathAndMp4Encoder", ok,
               ok ? ".picam Catmull-Rom + 12-frame H.264 MP4 (ftyp OK)" : (err.empty() ? "cam/mp4 check failed" : err));
    }

    // 28. ZipModelAndMultiFormatImageImport (.zip Deflate/Store + Zip-Slip block + glTF + WIC BMP + TGA + PBR auto-binding)
    {
        std::string err;
        // Build a valid 4x4 24-bit uncompressed BMP (solid RGB 220, 90, 40)
        std::vector<uint8_t> bmp(54 + 4 * 4 * 3, 0);
        bmp[0] = 'B'; bmp[1] = 'M';
        const uint32_t bmpSize = static_cast<uint32_t>(bmp.size());
        const uint32_t bmpOff = 54u;
        const uint32_t dibSize = 40u;
        const int32_t bw = 4, bh = 4;
        const uint16_t planes = 1, bpp = 24;
        std::memcpy(&bmp[2], &bmpSize, 4);
        std::memcpy(&bmp[10], &bmpOff, 4);
        std::memcpy(&bmp[14], &dibSize, 4);
        std::memcpy(&bmp[18], &bw, 4);
        std::memcpy(&bmp[22], &bh, 4);
        std::memcpy(&bmp[26], &planes, 2);
        std::memcpy(&bmp[28], &bpp, 2);
        for (size_t i = 0; i < 16; ++i) {
            bmp[54 + i * 3 + 0] = 40;  // B
            bmp[54 + i * 3 + 1] = 90;  // G
            bmp[54 + i * 3 + 2] = 220; // R
        }

        // Build a valid 4x4 24-bit uncompressed top-down TGA normal map (128, 128, 255)
        std::vector<uint8_t> tga(18 + 4 * 4 * 3, 0);
        tga[2] = 2; // uncompressed true-color
        tga[12] = 4; tga[14] = 4;
        tga[16] = 24;
        tga[17] = 0x20; // top-to-bottom
        for (size_t i = 0; i < 16; ++i) {
            tga[18 + i * 3 + 0] = 255; // B
            tga[18 + i * 3 + 1] = 128; // G
            tga[18 + i * 3 + 2] = 128; // R
        }

        // Build a minimal valid glTF 2.0 triangle mesh + mesh.bin referencing BMP albedo & TGA normal
        const float triData[] = {
            // positions (9 floats = 36 bytes)
            0.0f, 0.0f, 0.0f,
            1.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f,
            // uvs (6 floats = 24 bytes)
            0.0f, 0.0f,
            1.0f, 0.0f,
            0.0f, 1.0f
        };
        const uint16_t idxData[] = {0, 1, 2, 0}; // padded to 4-byte boundary (8 bytes)
        std::vector<uint8_t> binBuf(sizeof(triData) + sizeof(idxData));
        std::memcpy(binBuf.data(), triData, sizeof(triData));
        std::memcpy(binBuf.data() + sizeof(triData), idxData, sizeof(idxData));

        const std::string gltfJson =
            R"({"asset":{"version":"2.0"},)"
            R"("buffers":[{"uri":"mesh.bin","byteLength":68}],)"
            R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},{"buffer":0,"byteOffset":60,"byteLength":6}],)"
            R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}],)"
            R"("images":[{"uri":"textures/albedo_color.bmp"},{"uri":"textures/detail_normal.tga"}],)"
            R"("textures":[{"source":0},{"source":1}],)"
            R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"roughnessFactor":0.35,"metallicFactor":0.1},"normalTexture":{"index":1}}],)"
            R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],)"
            R"("nodes":[{"mesh":0}],)"
            R"("scenes":[{"nodes":[0]}],"scene":0})";
        std::vector<uint8_t> gltfBytes(gltfJson.begin(), gltfJson.end());

        const std::string zipPath = (tmpDir / "test_model_pack.zip").generic_string();
        bool ok = ZipArchive::CreateZipFromFiles(zipPath, {
            {"nested/scene.gltf", gltfBytes},
            {"nested/mesh.bin", binBuf},
            {"nested/textures/albedo_color.bmp", bmp},
            {"nested/textures/detail_normal.tga", tga}
        }, err);

        // Confirm Zip-Slip traversal is rejected safely
        if (ok) {
            const std::string badZip = (tmpDir / "bad_slip.zip").generic_string();
            const std::vector<uint8_t> badPayload{'x'};
            std::vector<std::string> badOut;
            std::string badErr;
            const bool createdBad = ZipArchive::CreateZipFromFiles(badZip, {{"../escape.txt", badPayload}}, err);
            const bool blocked = createdBad && !ZipArchive::ExtractToDirectory(badZip, (tmpDir / "slip_dst").generic_string(), badOut, badErr);
            const bool escaped = fs::exists(tmpDir / "escape.txt", ec);
            ok = blocked && !escaped;
            if (!ok && err.empty()) err = "Zip-Slip protection failed";
        }

        ImportedModelInfo info;
        if (ok) {
            ok = ModelImporter::PrepareModelImport(zipPath, (tmpDir / "zip_proj").generic_string(), info, err) &&
                 info.extractedFileCount == 4 &&
                 info.modelPath.find("scene.gltf") != std::string::npos &&
                 info.albedoPath.find("albedo_color.bmp") != std::string::npos &&
                 info.normalPath.find("detail_normal.tga") != std::string::npos;
            if (!ok && err.empty()) err = "ModelImporter did not resolve glTF or textures from ZIP";
        }

        MeshData mesh;
        if (ok) {
            ok = ModelLoader::LoadFromFile(info.modelPath, mesh, err) &&
                 mesh.vertices.size() == 3 && mesh.indices.size() == 3;
            if (!ok && err.empty()) err = "Extracted glTF geometry mismatch";
        }

        if (ok) {
            ImageRGBA bmpImg, tgaImg;
            const bool bmpOk = ImageIO::LoadImage(info.albedoPath, bmpImg, err) &&
                               bmpImg.width == 4 && bmpImg.height == 4 &&
                               bmpImg.pixels[0] == 220 && bmpImg.pixels[1] == 90 && bmpImg.pixels[2] == 40;
            const bool tgaOk = bmpOk && ImageIO::LoadImage(info.normalPath, tgaImg, err) &&
                               tgaImg.width == 4 && tgaImg.height == 4 &&
                               tgaImg.pixels[0] == 128 && tgaImg.pixels[1] == 128 && tgaImg.pixels[2] == 255;
            ok = bmpOk && tgaOk;
            if (!ok && err.empty()) err = "WIC BMP or TGA pixel decode mismatch";
        }

        record("ZipModelAndMultiFormatImageImport", ok,
               ok ? "ZIP extract + Zip-Slip block + glTF + WIC BMP + TGA + PBR bind OK" : err);
    }

    // 29. CameraFlyLookAndMovement (SetDirectPose sync + invariant-eye FlyLook + MoveLocal + close-range Zoom glide)
    {
        Camera cam;
        cam.SetDirectPose({1.0f, 2.0f, -6.0f}, {1.0f, 2.0f, 0.0f});
        const auto eyeBefore = cam.GetPosition();
        cam.FlyLook(-25.0f, 10.0f);
        const auto eyeAfterLook = cam.GetPosition();
        const auto fwdAfterLook = cam.GetForward();
        const bool eyeInvariant =
            std::fabs(eyeAfterLook[0] - eyeBefore[0]) < 1e-3f &&
            std::fabs(eyeAfterLook[1] - eyeBefore[1]) < 1e-3f &&
            std::fabs(eyeAfterLook[2] - eyeBefore[2]) < 1e-3f;
        const bool rotatedRight = fwdAfterLook[0] > 0.2f;

        const auto rightVec = cam.GetRight();
        const auto tgtBefore = cam.GetTarget();
        cam.MoveLocal(3.0f, 1.5f, 0.75f);
        const auto eyeAfterMove = cam.GetPosition();
        const auto tgtAfterMove = cam.GetTarget();
        const float dx = fwdAfterLook[0] * 3.0f + rightVec[0] * 1.5f;
        const float dy = fwdAfterLook[1] * 3.0f + rightVec[1] * 1.5f + 0.75f;
        const float dz = fwdAfterLook[2] * 3.0f + rightVec[2] * 1.5f;
        const bool moveOk =
            std::fabs((eyeAfterMove[0] - eyeAfterLook[0]) - dx) < 1e-3f &&
            std::fabs((eyeAfterMove[1] - eyeAfterLook[1]) - dy) < 1e-3f &&
            std::fabs((eyeAfterMove[2] - eyeAfterLook[2]) - dz) < 1e-3f &&
            std::fabs((tgtAfterMove[0] - tgtBefore[0]) - dx) < 1e-3f &&
            std::fabs((tgtAfterMove[1] - tgtBefore[1]) - dy) < 1e-3f &&
            std::fabs((tgtAfterMove[2] - tgtBefore[2]) - dz) < 1e-3f;

        // Close-range zoom must glide forward instead of stalling
        cam.FocusOn({0.0f, 0.0f, 0.0f}, 0.9f);
        const auto eyePreZoom = cam.GetPosition();
        cam.Zoom(2.0f);
        const auto eyePostZoom = cam.GetPosition();
        const float zoomTravel = std::sqrt(
            (eyePostZoom[0] - eyePreZoom[0]) * (eyePostZoom[0] - eyePreZoom[0]) +
            (eyePostZoom[1] - eyePreZoom[1]) * (eyePostZoom[1] - eyePreZoom[1]) +
            (eyePostZoom[2] - eyePreZoom[2]) * (eyePostZoom[2] - eyePreZoom[2]));
        const bool zoomOk = zoomTravel > 1.0f;

        const bool ok = eyeInvariant && rotatedRight && moveOk && zoomOk;
        record("CameraFlyLookAndMovement", ok,
               ok ? "SetDirectPose sync + invariant-eye FlyLook + MoveLocal + close Zoom glide OK"
                  : ("eyeInv=" + std::to_string(eyeInvariant) + " rot=" + std::to_string(rotatedRight) +
                     " move=" + std::to_string(moveOk) + " zoom=" + std::to_string(zoomOk)));
    }

    // 30. MultiBackendRendererFactoryAndParity (DX12, DX11, Vulkan, OpenGL factory + honest Metal Windows guard)
    {
        bool ok =
            ParseGraphicsBackend("dx12") == GraphicsBackend::DX12 &&
            ParseGraphicsBackend("dx11") == GraphicsBackend::DX11 &&
            ParseGraphicsBackend("vulkan") == GraphicsBackend::Vulkan &&
            ParseGraphicsBackend("opengl") == GraphicsBackend::OpenGL &&
            ParseGraphicsBackend("metal") == GraphicsBackend::Metal &&
            IsGraphicsBackendAvailableOnHost(GraphicsBackend::DX12) &&
            IsGraphicsBackendAvailableOnHost(GraphicsBackend::DX11) &&
            IsGraphicsBackendAvailableOnHost(GraphicsBackend::OpenGL);

#ifdef PI_HAS_VULKAN
        ok = ok && IsGraphicsBackendAvailableOnHost(GraphicsBackend::Vulkan);
#endif
#ifdef _WIN32
        ok = ok && !IsGraphicsBackendAvailableOnHost(GraphicsBackend::Metal);
#endif

        std::string err;
        for (GraphicsBackend b : {GraphicsBackend::DX12, GraphicsBackend::DX11, GraphicsBackend::OpenGL
#ifdef PI_HAS_VULKAN
            , GraphicsBackend::Vulkan
#endif
        }) {
            auto r = CreateRenderer(b, err);
            if (!r || r->Backend() != b) { ok = false; break; }
        }

        auto mtl = CreateRenderer(GraphicsBackend::Metal, err);
#ifdef _WIN32
        std::string mtlErr;
        const bool mtlHonest = mtl && mtl->Backend() == GraphicsBackend::Metal &&
                               !mtl->Initialize(nullptr, 320, 200, mtlErr) &&
                               mtlErr.find("macOS") != std::string::npos;
        ok = ok && mtlHonest;
#else
        ok = ok && (mtl != nullptr);
#endif
        record("MultiBackendRendererFactoryAndParity", ok,
               ok ? "DX12/DX11/Vulkan/OpenGL factory + Metal macOS guard OK" : (err.empty() ? "backend parity check failed" : err));
    }

    // 31. CrossPlatformBuildTemplatesAndPresets (CMakePresets.json + Android/Linux/macOS scaffolds)
    {
        fs::path rootDir = fs::current_path(ec);
        if (!fs::exists(rootDir / "CMakePresets.json", ec) && fs::exists(rootDir.parent_path() / "CMakePresets.json", ec)) {
            rootDir = rootDir.parent_path();
        }
        bool ok = true;
        std::string missing;
        for (const char* rel : {
            "CMakePresets.json",
            "Platform/Android/settings.gradle.kts",
            "Platform/Android/app/build.gradle.kts",
            "Platform/Android/app/src/main/AndroidManifest.xml",
            "Platform/Android/app/src/main/cpp/CMakeLists.txt",
            "Platform/Android/app/src/main/cpp/PiAndroidMain.cpp",
            "Platform/Linux/build_linux.sh",
            "Platform/Linux/PiGame.desktop.in",
            "Platform/macOS/Info.plist.in",
            "Platform/macOS/build_macos.sh",
            "Source/Runtime/main_posix.cpp"
        }) {
            const fs::path p = rootDir / rel;
            if (!fs::exists(p, ec) || fs::file_size(p, ec) == 0) {
                ok = false;
                missing = rel;
                break;
            }
        }
        if (ok) {
            std::ifstream pf(rootDir / "CMakePresets.json");
            const std::string text((std::istreambuf_iterator<char>(pf)), std::istreambuf_iterator<char>());
            ok = text.find("windows-release") != std::string::npos &&
                 text.find("linux-release") != std::string::npos &&
                 text.find("macos-universal") != std::string::npos &&
                 text.find("android-arm64") != std::string::npos;
            if (!ok) missing = "CMakePresets.json missing required presets";
        }
        record("CrossPlatformBuildTemplatesAndPresets", ok,
               ok ? "CMakePresets + Android/Linux/macOS build scaffolds OK" : ("Missing: " + missing));
    }

    // 32. NvidiaPhysXSimulationAndQueries (gravity, impulse, contact callback, raycast, overlap, joint, character, vehicle, soft body, ragdoll)
    {
        Scene ps;
        Entity& ground = ps.CreateEntity("Ground", PrimitiveType::Cube);
        ground.transform.position = {0.0f, -0.5f, 0.0f};
        ground.transform.scale = {60.0f, 1.0f, 60.0f};
        ground.physics.enabled = true;
        ground.physics.motionType = PhysicsMotionType::Static;
        ground.physics.shapeType = PhysicsShapeType::Box;

        Entity& box = ps.CreateEntity("DynBox", PrimitiveType::Cube);
        const uint32_t boxId = box.id;
        box.transform.position = {0.0f, 3.0f, 0.0f};
        box.transform.scale = {1.0f, 1.0f, 1.0f};
        box.physics.enabled = true;
        box.physics.motionType = PhysicsMotionType::Dynamic;
        box.physics.mass = 2.0f;

        Entity& hingeBody = ps.CreateEntity("HingeArm", PrimitiveType::Cube);
        hingeBody.transform.position = {6.0f, 3.0f, 0.0f};
        hingeBody.physics.enabled = true;
        hingeBody.physics.motionType = PhysicsMotionType::Dynamic;
        hingeBody.constraint.enabled = true;
        hingeBody.constraint.type = ConstraintType::Hinge;
        hingeBody.constraint.axis = {0.0f, 0.0f, 1.0f};
        hingeBody.constraint.limitMin = -45.0f;
        hingeBody.constraint.limitMax = 45.0f;

        Entity& hero = ps.CreateEntity("Hero", PrimitiveType::Capsule);
        const uint32_t heroId = hero.id;
        hero.transform.position = {-5.0f, 1.0f, 0.0f};
        hero.character.enabled = true;
        hero.character.driveFromInput = false;

        Entity& car = ps.CreateEntity("TestCar", PrimitiveType::Cube);
        const uint32_t carId = car.id;
        car.transform.position = {0.0f, 1.1f, -10.0f};
        car.transform.scale = {2.0f, 0.8f, 4.2f};
        car.physics.enabled = true;
        car.physics.motionType = PhysicsMotionType::Dynamic;
        car.physics.mass = 1200.0f;
        car.vehicle.enabled = true;
        car.vehicle.driveFromInput = false;

        Entity& cloth = ps.CreateEntity("TestCloth", PrimitiveType::Plane);
        const uint32_t clothId = cloth.id;
        cloth.transform.position = {-10.0f, 3.0f, 0.0f};
        cloth.transform.rotationDeg = {90.0f, 0.0f, 0.0f};
        cloth.softBody.enabled = true;
        cloth.softBody.gridWidth = 5;
        cloth.softBody.gridHeight = 5;
        cloth.softBody.pinTopCorners = true;

        PhysicsWorld pw;
        std::atomic<int> impacts{0};
        pw.SetCollisionCallback([&](const CollisionEvent& ev) {
            if (!ev.isSensor) impacts.fetch_add(1);
        });
        std::string err;
        bool ok = pw.Start(ps, err);
        if (ok) {
            ok = pw.VehicleCount() == 1 && pw.CharacterCount() == 1 &&
                 pw.SoftBodyCount() == 1 && pw.ConstraintCount() >= 1 &&
                 pw.GetSoftBodyVertexCount(clothId) == 25;
        }
        std::array<float, 3> clothCorner0{}, clothBottom0{};
        if (ok) {
            pw.GetSoftBodyVertexPosition(clothId, 0, clothCorner0);
            pw.GetSoftBodyVertexPosition(clothId, 22, clothBottom0);
        }
        if (ok) {
            // Settle for 1.2s
            for (int i = 0; i < 72; ++i) {
                pw.Step(ps, 1.0f / 60.0f, nullptr);
            }
            const Entity* boxAfter = ps.FindEntity(boxId);
            const bool landedOk = boxAfter && boxAfter->transform.position[1] > 0.2f && boxAfter->transform.position[1] < 1.2f;
            const bool hitCallbackOk = impacts.load() > 0;
            const bool rayOk = pw.Raycast({0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f).hit;
            const bool overlapOk = !pw.OverlapSphere({0.0f, 0.5f, 0.0f}, 1.5f).empty();
            const bool pointOk = !pw.CollidePoint({0.0f, -0.5f, 0.0f}).empty();
            const bool charGroundOk = pw.IsCharacterGrounded(heroId);
            const float heroX0 = ps.FindEntity(heroId)->transform.position[0];
            pw.SetCharacterInput(heroId, {1.0f, 0.0f}, false);
            pw.SetVehicleInput(carId, 1.0f, 0.0f, 0.0f, false);
            pw.ApplyImpulse(boxId, {10.0f, 0.0f, 0.0f});
            pw.Step(ps, 1.0f / 60.0f, nullptr);
            const bool impulseOk = pw.GetLinearVelocity(boxId)[0] > 0.5f;
            for (int i = 0; i < 59; ++i) {
                pw.Step(ps, 1.0f / 60.0f, nullptr);
            }
            const bool charMovedOk = ps.FindEntity(heroId)->transform.position[0] > heroX0 + 0.5f;
            const VehicleTelemetry vt = pw.GetVehicleTelemetry(carId);
            const bool vehOk = vt.valid && vt.groundedWheels >= 4 && vt.speedKmh > 1.0f && vt.gear >= 1 && vt.engineRpm > 0.0f;
            std::array<float, 3> clothCorner1{}, clothBottom1{};
            pw.GetSoftBodyVertexPosition(clothId, 0, clothCorner1);
            pw.GetSoftBodyVertexPosition(clothId, 22, clothBottom1);
            const bool clothOk = std::fabs(clothCorner1[1] - clothCorner0[1]) < 0.02f && clothBottom1[1] < clothBottom0[1] - 0.1f;
            const bool ragOk = pw.SpawnRagdoll({5.0f, 3.0f, 0.0f}) && pw.RagdollCount() == 1;
            ok = landedOk && hitCallbackOk && rayOk && overlapOk && pointOk &&
                 charGroundOk && charMovedOk && impulseOk && vehOk && clothOk && ragOk;
            if (!ok) {
                err = "land=" + std::to_string(landedOk) + " cb=" + std::to_string(hitCallbackOk) +
                      " ray=" + std::to_string(rayOk) + " ov=" + std::to_string(overlapOk) +
                      " pt=" + std::to_string(pointOk) + " cg=" + std::to_string(charGroundOk) +
                      " cm=" + std::to_string(charMovedOk) + " imp=" + std::to_string(impulseOk) +
                      " veh=" + std::to_string(vehOk) + "(w=" + std::to_string(vt.groundedWheels) +
                      ",kmh=" + std::to_string(static_cast<int>(vt.speedKmh)) + ")" +
                      " cl=" + std::to_string(clothOk) + " rag=" + std::to_string(ragOk);
            }
        }
        pw.Stop();
        record("NvidiaPhysXSimulationAndQueries", ok,
               ok ? "PhysX 5 gravity/contact/impulse/raycast/overlap/joint/char/vehicle/cloth/ragdoll OK" : err);
    }

    // 33. CameraEntityLockAndLookAt (LookAtPoint + MoveLocal + SyncLookAtEntities + parented target world position)
    {
        auto dot3 = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        };
        auto normDir = [](const std::array<float, 3>& from, const std::array<float, 3>& to) {
            const float dx = to[0] - from[0];
            const float dy = to[1] - from[1];
            const float dz = to[2] - from[2];
            const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (len < 1e-6f) return std::array<float, 3>{0.0f, 0.0f, 1.0f};
            return std::array<float, 3>{dx / len, dy / len, dz / len};
        };

        Camera cam;
        cam.SetDirectPose({0.0f, 2.0f, -8.0f}, {0.0f, 2.0f, 0.0f});
        bool ok = true;
        for (const std::array<float, 3> tgt : {
            std::array<float, 3>{10.0f, 5.0f, 4.0f},
            std::array<float, 3>{-14.0f, -2.0f, 12.0f},
            std::array<float, 3>{3.0f, 8.0f, -15.0f}
        }) {
            cam.MoveLocal(0.5f, 1.0f, 0.25f);
            cam.LookAtPoint(tgt);
            const auto eye = cam.GetPosition();
            const auto fwd = cam.GetForward();
            if (dot3(fwd, normDir(eye, tgt)) < 0.999f) {
                ok = false;
            }
        }

        // Parented target entity moving in world space: SyncLookAtEntities + UpdateFromComponent must track true world pos.
        Scene cs;
        Entity& parent = cs.CreateEntity("RigParent", PrimitiveType::Empty);
        const uint32_t parentId = parent.id;
        parent.transform.position = {10.0f, 0.0f, 5.0f};

        Entity& child = cs.CreateEntity("MovingTarget", PrimitiveType::Cube);
        const uint32_t childId = child.id;
        cs.SetParent(childId, parentId);
        child.transform.position = {4.0f, 3.0f, 2.0f};

        Entity& camEnt = cs.CreateEntity("TrackCam", PrimitiveType::Empty);
        const uint32_t camId = camEnt.id;
        camEnt.transform.position = {0.0f, 1.0f, -6.0f};
        camEnt.camera.enabled = true;
        camEnt.camera.isMain = true;
        camEnt.camera.mode = CameraMode::LookAt;
        camEnt.camera.targetEntityName = "MovingTarget";
        camEnt.camera.lookAtOffset = {0.0f, 0.0f, 0.0f};

        Camera::SyncLookAtEntities(cs);
        const Entity* ce = cs.FindEntity(camId);
        const auto childWorld = cs.ComputeWorldTransform(childId).position;
        const auto wantDir = normDir(ce->transform.position, childWorld);
        // Compute +Z rotated by ce->transform.rotationDeg (pitch=X, yaw=Y, roll=0 LH convention)
        const float px = ce->transform.rotationDeg[0] * (3.14159265358979323846f / 180.0f);
        const float py = ce->transform.rotationDeg[1] * (3.14159265358979323846f / 180.0f);
        const std::array<float, 3> rotFwd{
            std::cos(px) * std::sin(py),
            -std::sin(px),
            std::cos(px) * std::cos(py)
        };
        const bool eulerOk = dot3(rotFwd, wantDir) > 0.999f;

        Camera playCam;
        playCam.UpdateFromComponent(cs, *ce, 0.016f);
        const bool compOk = dot3(playCam.GetForward(), normDir(playCam.GetPosition(), childWorld)) > 0.999f;

        // Move parent; verify camera re-orients to new world position
        cs.FindEntity(parentId)->transform.position = {-12.0f, 6.0f, -10.0f};
        Camera::SyncLookAtEntities(cs);
        const auto childWorld2 = cs.ComputeWorldTransform(childId).position;
        Camera playCam2;
        playCam2.UpdateFromComponent(cs, *cs.FindEntity(camId), 0.016f);
        const bool retrackOk = dot3(playCam2.GetForward(), normDir(playCam2.GetPosition(), childWorld2)) > 0.999f;

        // FollowChase with empty Target: (a) self entity with Camera component, (b) child camera under parent.
        Entity& selfCar = cs.CreateEntity("SelfFollowCar", PrimitiveType::Cube);
        const uint32_t selfCarId = selfCar.id;
        selfCar.transform.position = {3.0f, 1.0f, -4.0f};
        selfCar.camera.enabled = true;
        selfCar.camera.isMain = false;
        selfCar.camera.mode = CameraMode::FollowChase;
        selfCar.camera.targetEntityName.clear();
        selfCar.camera.followOffset = {10.0f, 13.2f, 10.0f};
        selfCar.camera.lookAtOffset = {0.0f, 0.9f, 0.0f};
        Camera selfFollowCam;
        selfFollowCam.UpdateFromComponent(cs, *cs.FindEntity(selfCarId), 0.016f);
        const std::array<float, 3> selfWantPos{13.0f, 14.2f, 6.0f};
        const std::array<float, 3> selfWantLook{3.0f, 1.9f, -4.0f};
        const auto selfGotPos = selfFollowCam.GetPosition();
        const bool selfPosOk = std::fabs(selfGotPos[0] - selfWantPos[0]) < 1e-3f &&
                               std::fabs(selfGotPos[1] - selfWantPos[1]) < 1e-3f &&
                               std::fabs(selfGotPos[2] - selfWantPos[2]) < 1e-3f;
        const bool selfDirOk = dot3(selfFollowCam.GetForward(), normDir(selfGotPos, selfWantLook)) > 0.999f;

        Entity& childFollow = cs.CreateEntity("ChildFollowCam", PrimitiveType::Empty);
        const uint32_t childFollowId = childFollow.id;
        cs.SetParent(childFollowId, selfCarId);
        childFollow.camera.enabled = true;
        childFollow.camera.isMain = false;
        childFollow.camera.mode = CameraMode::FollowChase;
        childFollow.camera.targetEntityName.clear();
        childFollow.camera.followOffset = {10.0f, 13.2f, 10.0f};
        childFollow.camera.lookAtOffset = {0.0f, 0.9f, 0.0f};
        Camera childFollowCam;
        childFollowCam.UpdateFromComponent(cs, *cs.FindEntity(childFollowId), 0.016f);
        const auto childGotPos = childFollowCam.GetPosition();
        const bool childPosOk = std::fabs(childGotPos[0] - selfWantPos[0]) < 1e-3f &&
                                std::fabs(childGotPos[1] - selfWantPos[1]) < 1e-3f &&
                                std::fabs(childGotPos[2] - selfWantPos[2]) < 1e-3f;
        const bool childDirOk = dot3(childFollowCam.GetForward(), normDir(childGotPos, selfWantLook)) > 0.999f;

        ok = ok && eulerOk && compOk && retrackOk && selfPosOk && selfDirOk && childPosOk && childDirOk;
        record("CameraEntityLockAndLookAt", ok,
               ok ? "LookAtPoint + MoveLocal + SyncLookAtEntities + parented/self FollowChase OK"
                  : ("euler=" + std::to_string(eulerOk) + " comp=" + std::to_string(compOk) +
                     " retrack=" + std::to_string(retrackOk) + " selfPos=" + std::to_string(selfPosOk) +
                     " selfDir=" + std::to_string(selfDirOk) + " childPos=" + std::to_string(childPosOk) +
                     " childDir=" + std::to_string(childDirOk)));
    }

    // 34. GltfColorFixAndUnrealFabAssets (multi-material GLB #mat=N, linear->sRGB, MR green-channel unpack, USHORT UVs, UE .uasset StaticMesh + PF_DXT1 Texture2D + Fab ZIP)
    {
        bool ok = true;
        std::string err;

        // --- Part A: Multi-material GLB with linear baseColorFactor, embedded MR PNG (R=0,G=200,B=0), and normalized USHORT UVs ---
        const fs::path mrPngPath = tmpDir / "mr_src.png";
        std::vector<uint8_t> mrPx(4 * 4 * 4);
        for (size_t i = 0; i < 16; ++i) {
            mrPx[i * 4 + 0] = 0;   // unused in glTF MR
            mrPx[i * 4 + 1] = 200; // Roughness in G channel
            mrPx[i * 4 + 2] = 50;  // Metallic in B channel
            mrPx[i * 4 + 3] = 255;
        }
        ok = ImageIO::SavePng(mrPngPath.generic_string(), 4, 4, mrPx.data(), err);
        std::vector<uint8_t> mrPngBytes;
        if (ok) {
            std::ifstream pf(mrPngPath, std::ios::binary);
            mrPngBytes.assign((std::istreambuf_iterator<char>(pf)), std::istreambuf_iterator<char>());
            ok = !mrPngBytes.empty();
        }

        if (ok) {
            const float pos0[9] = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
            const float pos1[9] = {2.f, 0.f, 0.f, 3.f, 0.f, 0.f, 2.f, 1.f, 0.f};
            const uint16_t uvQ[6] = {0, 0, 65535, 0, 0, 65535};
            const uint16_t idx[4] = {0, 1, 2, 0};

            std::vector<uint8_t> bin;
            auto appendBytes = [&](const void* src, size_t n) -> size_t {
                const size_t off = bin.size();
                const auto* p = static_cast<const uint8_t*>(src);
                bin.insert(bin.end(), p, p + n);
                return off;
            };
            const size_t offP0 = appendBytes(pos0, sizeof(pos0));
            const size_t offP1 = appendBytes(pos1, sizeof(pos1));
            const size_t offUv = appendBytes(uvQ, sizeof(uvQ));
            const size_t offIx = appendBytes(idx, sizeof(idx));
            const size_t offMr = appendBytes(mrPngBytes.data(), mrPngBytes.size());
            while ((bin.size() & 3u) != 0) bin.push_back(0);

            std::string json =
                "{\"asset\":{\"version\":\"2.0\"},"
                "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}],"
                "\"bufferViews\":["
                "{\"buffer\":0,\"byteOffset\":" + std::to_string(offP0) + ",\"byteLength\":36},"
                "{\"buffer\":0,\"byteOffset\":" + std::to_string(offP1) + ",\"byteLength\":36},"
                "{\"buffer\":0,\"byteOffset\":" + std::to_string(offUv) + ",\"byteLength\":12},"
                "{\"buffer\":0,\"byteOffset\":" + std::to_string(offIx) + ",\"byteLength\":6},"
                "{\"buffer\":0,\"byteOffset\":" + std::to_string(offMr) + ",\"byteLength\":" + std::to_string(mrPngBytes.size()) + "}],"
                "\"accessors\":["
                "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                "{\"bufferView\":2,\"componentType\":5123,\"normalized\":true,\"count\":3,\"type\":\"VEC2\"},"
                "{\"bufferView\":3,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}],"
                "\"images\":[{\"bufferView\":4,\"mimeType\":\"image/png\"}],"
                "\"textures\":[{\"source\":0}],"
                "\"materials\":["
                "{\"name\":\"MatRed\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.214,0.05,0.05,1.0],\"metallicRoughnessTexture\":{\"index\":0}}},"
                "{\"name\":\"MatBlue\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.05,0.214,0.5,1.0]}}],"
                "\"meshes\":[{\"primitives\":["
                "{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0},"
                "{\"attributes\":{\"POSITION\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":1}]}],"
                "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0}";
            while ((json.size() & 3u) != 0) json.push_back(' ');

            const uint32_t glbMagic = 0x46546C67u;
            const uint32_t glbVer = 2u;
            const uint32_t totalLen = static_cast<uint32_t>(12 + 8 + json.size() + 8 + bin.size());
            const uint32_t jsonLen = static_cast<uint32_t>(json.size());
            const uint32_t jsonType = 0x4E4F534Au;
            const uint32_t binLen = static_cast<uint32_t>(bin.size());
            const uint32_t binType = 0x004E4942u;

            const fs::path glbPath = tmpDir / "multi_color.glb";
            {
                std::ofstream out(glbPath, std::ios::binary);
                out.write(reinterpret_cast<const char*>(&glbMagic), 4);
                out.write(reinterpret_cast<const char*>(&glbVer), 4);
                out.write(reinterpret_cast<const char*>(&totalLen), 4);
                out.write(reinterpret_cast<const char*>(&jsonLen), 4);
                out.write(reinterpret_cast<const char*>(&jsonType), 4);
                out.write(json.data(), static_cast<std::streamsize>(json.size()));
                out.write(reinterpret_cast<const char*>(&binLen), 4);
                out.write(reinterpret_cast<const char*>(&binType), 4);
                out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
            }

            ImportedModelInfo glbInfo;
            const bool impOk = ModelImporter::PrepareModelImport(glbPath.generic_string(), (tmpDir / "glb_proj").generic_string(), glbInfo, err);
            const bool multiOk = impOk && glbInfo.subParts.size() == 2;
            const bool srgbOk = multiOk && glbInfo.subParts[0].baseColor[0] > 0.45f && glbInfo.subParts[0].baseColor[0] < 0.55f;
            ImageRGBA roughImg;
            const bool roughOk = multiOk && !glbInfo.subParts[0].roughnessPath.empty() &&
                                 ImageIO::LoadImage(glbInfo.subParts[0].roughnessPath, roughImg, err) &&
                                 roughImg.pixels.size() >= 4 && roughImg.pixels[0] == 200;
            MeshData sub0, sub1;
            const bool subMeshOk = multiOk &&
                                   ModelLoader::LoadFromFile(glbInfo.subParts[0].meshPath, sub0, err) &&
                                   ModelLoader::LoadFromFile(glbInfo.subParts[1].meshPath, sub1, err) &&
                                   sub0.vertices.size() == 3 && sub1.vertices.size() == 3 &&
                                   sub0.vertices[1].uv[0] > 0.99f && sub1.vertices[0].position[0] > 1.5f;
            ok = impOk && multiOk && srgbOk && roughOk && subMeshOk;
            if (!ok && err.empty()) {
                err = "GLB multi=" + std::to_string(multiOk) + " srgb=" + std::to_string(srgbOk) +
                      " rough=" + std::to_string(roughOk) + " sub=" + std::to_string(subMeshOk);
            }
        }

        // --- Part B: Synthetic UE5 .uasset StaticMesh + PF_DXT1 Texture2D inside Fab ZIP ---
        if (ok) {
            auto pushLe32 = [](std::vector<uint8_t>& v, uint32_t x) {
                for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>((x >> (i * 8)) & 0xFFu));
            };
            auto pushLe16 = [](std::vector<uint8_t>& v, uint16_t x) {
                v.push_back(static_cast<uint8_t>(x & 0xFFu));
                v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
            };
            auto pushF32 = [&](std::vector<uint8_t>& v, float f) {
                uint32_t bits = 0; std::memcpy(&bits, &f, 4); pushLe32(v, bits);
            };
            auto pushFString = [&](std::vector<uint8_t>& v, const std::string& s) {
                pushLe32(v, static_cast<uint32_t>(s.size() + 1));
                v.insert(v.end(), s.begin(), s.end());
                v.push_back(0);
            };
            auto makeUassetHeader = [&](const std::vector<std::string>& names) -> std::vector<uint8_t> {
                std::vector<uint8_t> h;
                pushLe32(h, 0x9E2A83C1u); // magic
                pushLe32(h, static_cast<uint32_t>(-8)); // LegacyFileVersion (UE5)
                pushLe32(h, 0);   // LegacyUE3Version
                pushLe32(h, 522); // UE4 version
                pushLe32(h, 1004);// UE5 version
                pushLe32(h, 0);   // Licensee
                pushLe32(h, 0);   // CustomVersionCount
                const size_t totalHeaderPos = h.size();
                pushLe32(h, 0);   // TotalHeaderSize placeholder
                pushFString(h, "None");
                pushLe32(h, 0);   // PackageFlags
                pushLe32(h, static_cast<uint32_t>(names.size()));
                const size_t nameOffPos = h.size();
                pushLe32(h, 0);   // NameOffset placeholder
                pushLe32(h, 0); pushLe32(h, 0); // GatherableTextData
                pushLe32(h, 1); pushLe32(h, 0); // ExportCount/Off
                pushLe32(h, 1); pushLe32(h, 0); // ImportCount/Off
                const uint32_t nameOff = static_cast<uint32_t>(h.size());
                std::memcpy(h.data() + nameOffPos, &nameOff, 4);
                for (const std::string& n : names) {
                    pushFString(h, n);
                    pushLe32(h, 0); // non-case/case-preserving hash
                }
                const uint32_t totalHdr = static_cast<uint32_t>(h.size());
                std::memcpy(h.data() + totalHeaderPos, &totalHdr, 4);
                return h;
            };

            // StaticMesh .uasset
            std::vector<uint8_t> smBytes = makeUassetHeader({"StaticMesh", "SM_Test"});
            pushLe32(smBytes, 12); // Stride
            pushLe32(smBytes, 3);  // NumVertices
            pushLe32(smBytes, 12); // ElementSize
            pushLe32(smBytes, 3);  // ElementCount
            // UE cm Z-up -> Pi m Y-up: (ux,uy,uz) -> (uy*0.01, uz*0.01, ux*0.01)
            pushF32(smBytes, 100.f); pushF32(smBytes, 200.f); pushF32(smBytes, 300.f);
            pushF32(smBytes, 200.f); pushF32(smBytes, 200.f); pushF32(smBytes, 300.f);
            pushF32(smBytes, 100.f); pushF32(smBytes, 400.f); pushF32(smBytes, 300.f);
            pushLe32(smBytes, 2); // 16-bit indices
            pushLe32(smBytes, 3); // 3 indices
            pushLe16(smBytes, 0); pushLe16(smBytes, 1); pushLe16(smBytes, 2);

            // Texture2D .uasset (4x4 solid green PF_DXT1)
            std::vector<uint8_t> texBytes = makeUassetHeader({"Texture2D", "PF_DXT1", "T_Test_BC"});
            pushLe32(texBytes, 4); // SizeX
            pushLe32(texBytes, 4); // SizeY
            pushLe32(texBytes, 8); // BC1 block byte size
            pushLe16(texBytes, 0x07E0u); // pure green RGB565
            pushLe16(texBytes, 0x07E0u);
            pushLe32(texBytes, 0);

            const std::string fabZip = (tmpDir / "fab_asset.zip").generic_string();
            ok = ZipArchive::CreateZipFromFiles(fabZip, {
                {"SM_Test.uasset", smBytes},
                {"T_Test_BC.uasset", texBytes}
            }, err);

            ImportedModelInfo fabInfo;
            if (ok) {
                const bool impFab = ModelImporter::PrepareModelImport(fabZip, (tmpDir / "fab_proj").generic_string(), fabInfo, err);
                const bool pickSm = fabInfo.modelPath.find("SM_Test.uasset") != std::string::npos;
                const bool hasAlb = !fabInfo.albedoPath.empty();
                ok = impFab && pickSm && hasAlb;
                if (!ok && err.empty()) {
                    err = "fab imp=" + std::to_string(impFab) + " pickSm=" + std::to_string(pickSm) +
                          "(" + fabInfo.modelPath + ") hasAlb=" + std::to_string(hasAlb);
                }
            }
            UassetPackageInfo pkg;
            MeshData smMesh;
            ImageRGBA bc1Img;
            if (ok) {
                const bool inspOk = UnrealAssetLoader::InspectUasset(fabInfo.modelPath, pkg, err);
                const bool clsOk = pkg.assetClass == "StaticMesh" && pkg.ue5Version == 1004;
                const bool meshOk = ModelLoader::LoadFromFile(fabInfo.modelPath, smMesh, err);
                const bool posOk = meshOk && smMesh.vertices.size() == 3 &&
                    std::fabs(smMesh.vertices[0].position[0] - 2.0f) < 1e-3f &&
                    std::fabs(smMesh.vertices[0].position[1] - 3.0f) < 1e-3f &&
                    std::fabs(smMesh.vertices[0].position[2] - 1.0f) < 1e-3f;
                const bool texOk = ImageIO::LoadImage(fabInfo.albedoPath, bc1Img, err) &&
                    bc1Img.width == 4 && bc1Img.height == 4 &&
                    bc1Img.pixels[0] < 10 && bc1Img.pixels[1] > 240 && bc1Img.pixels[2] < 10;
                ok = inspOk && clsOk && meshOk && posOk && texOk;
                if (!ok && err.empty()) {
                    err = "insp=" + std::to_string(inspOk) + " cls=" + pkg.assetClass +
                          " ue5=" + std::to_string(pkg.ue5Version) +
                          " mesh=" + std::to_string(meshOk) + " pos=" + std::to_string(posOk) +
                          " tex=" + std::to_string(texOk) +
                          " px=" + std::to_string(bc1Img.pixels.size() >= 3 ? bc1Img.pixels[0] : -1) + "," +
                          std::to_string(bc1Img.pixels.size() >= 3 ? bc1Img.pixels[1] : -1) + "," +
                          std::to_string(bc1Img.pixels.size() >= 3 ? bc1Img.pixels[2] : -1);
                }
            }
        }

        record("GltfColorFixAndUnrealFabAssets", ok,
               ok ? "GLB multi-mat #mat=N + linear->sRGB + MR-G + USHORT UV + UE5 .uasset StaticMesh/PF_DXT1/Fab ZIP OK" : err);
    }

    // 35. WorldTickDeterminism (300 fixed ticks across two isolated Worlds produce identical transform hash)
    {
        auto run300 = []() -> uint64_t {
            Scene sc;
            sc.Lighting().dayCycleEnabled = true;
            sc.Lighting().dayCycleSpeed = 0.25f;
            Entity& ball = sc.CreateEntity("Ball", PrimitiveType::Sphere);
            ball.transform.position = {0.0f, 8.0f, 0.0f};
            ball.physics.enabled = true;
            ball.physics.motionType = PhysicsMotionType::Dynamic;
            Entity& floor = sc.CreateEntity("Floor", PrimitiveType::Plane);
            floor.transform.scale = {20.0f, 1.0f, 20.0f};
            floor.physics.enabled = true;
            floor.physics.motionType = PhysicsMotionType::Static;

            PhysicsWorld pw;
            std::string perr;
            if (!pw.Start(sc, perr)) return 0;
            AnimationPlayer ap;
            SplineRunner sr;
            AiSystem ai;
            World w;
            WorldSubsystems ws{};
            ws.scene = &sc;
            ws.physics = &pw;
            ws.animPlayer = &ap;
            ws.splineRunner = &sr;
            ws.aiSystem = &ai;
            w.Bind(ws);
            w.StartPlay();
            for (int i = 0; i < 300; ++i) {
                w.Tick(1.0f / 60.0f, true, nullptr);
            }
            w.StopPlay();

            uint64_t hash = 14695981039346656037ull;
            auto mix = [&](float v) {
                const int32_t q = static_cast<int32_t>(std::lround(v * 1000.0f));
                hash ^= static_cast<uint64_t>(static_cast<uint32_t>(q));
                hash *= 1099511628211ull;
            };
            if (const Entity* b = sc.FindEntityByName("Ball")) {
                mix(b->transform.position[0]);
                mix(b->transform.position[1]);
                mix(b->transform.position[2]);
            }
            mix(sc.Lighting().timeOfDayHours);
            return hash;
        };

        const uint64_t h1 = run300();
        const uint64_t h2 = run300();
        const bool ok = (h1 != 0 && h1 == h2);
        record("WorldTickDeterminism", ok,
               ok ? ("300-frame dual World::Tick hash match (" + std::to_string(h1) + ")")
                  : ("hash mismatch h1=" + std::to_string(h1) + " h2=" + std::to_string(h2)));
    }

    // 36. SceneSerializerV18Chunked (roundtrip + unknown future chunk skipping)
    {
        bool ok = false;
        std::string err;
        Scene src;
        src.Lighting().sunIntensity = 4.25f;
        src.Physics().gravity = {0.0f, -12.5f, 0.0f};
        Entity& hero = src.CreateEntity("ChunkHero", PrimitiveType::Capsule);
        hero.transform.position = {5.5f, 2.0f, -3.25f};
        hero.tag = "Player";

        const fs::path p = tmpDir / "v18_chunked.piscene";
        if (SceneSerializer::SaveToFile(src, p.string(), err)) {
            // Inject a synthetic unknown chunk ("FUTR", 11 bytes) right before END! sentinel to prove forward-compatibility.
            std::ifstream in(p, std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            if (bytes.size() >= 8) {
                const std::string endChunk = bytes.substr(bytes.size() - 8);
                bytes.resize(bytes.size() - 8);
                const char futrTag[4]{'F', 'U', 'T', 'R'};
                const char futrPayload[] = "FUTURE_DATA";
                const uint32_t futrSize = static_cast<uint32_t>(sizeof(futrPayload) - 1);
                bytes.append(futrTag, 4);
                bytes.append(reinterpret_cast<const char*>(&futrSize), 4);
                bytes.append(futrPayload, futrSize);
                bytes.append(endChunk);
                std::ofstream out(p, std::ios::binary | std::ios::trunc);
                out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            }

            Scene dst;
            if (SceneSerializer::LoadFromFile(dst, p.string(), err)) {
                const Entity* loadedHero = dst.FindEntityByName("ChunkHero");
                ok = loadedHero != nullptr &&
                     loadedHero->tag == "Player" &&
                     std::fabs(loadedHero->transform.position[0] - 5.5f) < 1e-3f &&
                     std::fabs(dst.Lighting().sunIntensity - 4.25f) < 1e-3f &&
                     std::fabs(dst.Physics().gravity[1] - (-12.5f)) < 1e-3f;
            }
        }
        record("SceneSerializerV18Chunked", ok,
               ok ? "v18 chunked roundtrip + unknown FUTR chunk skipped cleanly" : err);
    }

    // 37. Dxr11PipelineAndCVars
    {
        ConsoleVars& cv = ConsoleVars::Instance();
        const bool hasAll = cv.Has("r.raytracing") && cv.Has("r.rt.shadows") &&
                            cv.Has("r.rt.ao") && cv.Has("r.rt.reflections");
        const float origShadow = cv.GetFloat("r.rt.shadows", 0.5f);
        const float origAo = cv.GetFloat("r.rt.ao", 0.55f);
        cv.SetFloat("r.rt.shadows", 2.5f); // clamps to 1.0
        const bool clampHi = std::fabs(cv.GetFloat("r.rt.shadows") - 1.0f) < 1e-4f;
        cv.SetFloat("r.rt.ao", -1.0f);     // clamps to 0.0
        const bool clampLo = std::fabs(cv.GetFloat("r.rt.ao") - 0.0f) < 1e-4f;
        const bool nanRejected = !cv.SetFloat("r.rt.ao", std::numeric_limits<float>::quiet_NaN());
        cv.SetFloat("r.rt.shadows", origShadow);
        cv.SetFloat("r.rt.ao", origAo);
        RenderStats st{};
        const bool statsDefaultsOk = !st.dxrActive && !st.dxrSupported &&
                                     st.dxrBlasCount == 0 && st.dxrTlasInstances == 0;
        const bool ok = hasAll && clampHi && clampLo && nanRejected && statsDefaultsOk;
        record("Dxr11PipelineAndCVars", ok,
               ok ? "r.raytracing / r.rt.shadows / r.rt.ao / r.rt.reflections + clamp + RenderStats OK"
                  : "DXR 1.1 CVar or RenderStats invariant failed");
    }

    // 38. TextureMipmapChainGeneration
    {
        std::vector<uint8_t> rgba(16 * 16 * 4, 0);
        for (size_t i = 0; i < 16 * 16; ++i) {
            rgba[i * 4 + 0] = 200;
            rgba[i * 4 + 1] = 100;
            rgba[i * 4 + 2] = 50;
            rgba[i * 4 + 3] = 255;
        }
        const auto mips = ImageIO::BuildMipChain(rgba.data(), 16, 16, 4);
        const bool ok = mips.size() == 5 &&
                        mips[0].width == 16 && mips[0].height == 16 &&
                        mips[1].width == 8  && mips[1].height == 8  &&
                        mips[4].width == 1  && mips[4].height == 1  &&
                        mips[4].pixels[0] == 200 && mips[4].pixels[1] == 100 &&
                        mips[4].pixels[2] == 50  && mips[4].pixels[3] == 255;
        record("TextureMipmapChainGeneration", ok,
               ok ? "16x16 -> 1x1 (5 mips) box filter preserved color OK"
                  : "mipmap chain count/dimensions/color mismatch");
    }

    // 39. NavGridDynamicObstacles
    {
        Scene s;
        s.Clear();
        NavGrid nav;
        NavGridConfig cfg{};
        cfg.halfExtent = 12.0f;
        cfg.cellSize = 1.0f;
        cfg.agentRadius = 0.0f;
        std::string err;
        bool ok = nav.Bake(s, cfg, err) && nav.IsPointWalkable(0.0f, 0.0f);
        const uint32_t origWalkable = nav.Stats().walkableCells;
        nav.SetObstacleCircle(0.0f, 0.0f, 2.0f, true);
        const bool blockedCenter = !nav.IsPointWalkable(0.0f, 0.0f) &&
                                   nav.Stats().walkableCells < origWalkable;
        nav.SetObstacleCircle(0.0f, 0.0f, 2.0f, false);
        const bool unblockedCenter = nav.IsPointWalkable(0.0f, 0.0f) &&
                                     nav.Stats().walkableCells == origWalkable;
        nav.SetObstacleBox(-1.0f, -1.0f, 1.0f, 1.0f, true);
        const bool boxBlocked = !nav.IsPointWalkable(0.0f, 0.0f);
        nav.SetObstacleBox(-1.0f, -1.0f, 1.0f, 1.0f, false);
        ok = ok && blockedCenter && unblockedCenter && boxBlocked && nav.IsPointWalkable(0.0f, 0.0f);
        record("NavGridDynamicObstacles", ok,
               ok ? "circle + box dynamic block/unblock + cell counts OK"
                  : "dynamic obstacle state mismatch");
    }

    // 40. Dxr11TemporalAndBlasFlags
    {
        ConsoleVars& cv = ConsoleVars::Instance();
        const bool hasTemporal = cv.Has("r.rt.temporal");
        const float origT = cv.GetFloat("r.rt.temporal", 0.78f);
        cv.SetFloat("r.rt.temporal", 5.0f);
        const bool clampHi = std::fabs(cv.GetFloat("r.rt.temporal") - 0.95f) < 1e-4f;
        cv.SetFloat("r.rt.temporal", -2.0f);
        const bool clampLo = std::fabs(cv.GetFloat("r.rt.temporal") - 0.0f) < 1e-4f;
        cv.SetFloat("r.rt.temporal", origT);
        const bool ok = hasTemporal && clampHi && clampLo;
        record("Dxr11TemporalAndBlasFlags", ok,
               ok ? "r.rt.temporal clamp [0..0.95] OK" : "temporal CVar invariant failed");
    }

    // 41. PhysicsInterfaceAndDecoupling
    {
        Scene s;
        s.Clear();
        Entity& floor = s.CreateEntity("Floor", PrimitiveType::Cube);
        floor.transform.position = {0.0f, -0.5f, 0.0f};
        floor.transform.scale = {10.0f, 1.0f, 10.0f};
        floor.physics.enabled = true;
        floor.physics.motionType = PhysicsMotionType::Static;

        PhysicsWorld concrete;
        IPhysicsWorld& iface = concrete;
        std::string err;
        bool ok = iface.Start(s, err) && iface.IsRunning() && iface.BodyCount() == 1;
        iface.SetGravity({0.0f, -9.81f, 0.0f});
        const RaycastHit hit = iface.Raycast({0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
        ok = ok && hit.hit && hit.entityId == floor.id;
        iface.Stop();
        ok = ok && !iface.IsRunning();
        record("PhysicsInterfaceAndDecoupling", ok,
               ok ? "IPhysicsWorld polymorphic PhysX 5.13 start/raycast/stop OK"
                  : (err.empty() ? "IPhysicsWorld invariant failed" : err));
    }

    // 42. SceneV18FullRegression
    {
        Scene src;
        src.Clear();
        src.Lighting().sunIntensity = 3.5f;
        src.Lighting().bloomEnabled = true;
        src.Physics().gravity = {0.0f, -11.0f, 0.0f};
        Entity& root = src.CreateEntity("Root", PrimitiveType::Cube);
        root.transform.position = {1.0f, 2.0f, 3.0f};
        root.physics.enabled = true;
        root.material.isWater = true;
        Entity& cam = src.CreateEntity("MainCam", PrimitiveType::Empty);
        cam.camera.enabled = true;
        cam.camera.isMain = true;
        src.SetParent(cam.id, root.id);

        const fs::path goodPath = tmpDir / "v18_full.piscene";
        const fs::path badPath  = tmpDir / "v18_trunc.piscene";
        std::string err;
        bool ok = SceneSerializer::SaveToFile(src, goodPath.string(), err);
        if (ok) {
            Scene dst;
            ok = SceneSerializer::LoadFromFile(dst, goodPath.string(), err);
            const Entity* dRoot = dst.FindEntityByName("Root");
            const Entity* dCam  = dst.FindEntityByName("MainCam");
            ok = ok && dRoot && dCam && dCam->parentId == dRoot->id &&
                 dRoot->material.isWater && dRoot->physics.enabled &&
                 dCam->camera.enabled && dCam->camera.isMain &&
                 std::fabs(dst.Physics().gravity[1] - (-11.0f)) < 1e-3f;
        }
        // Corrupt/truncated file must fail cleanly without crashing
        if (ok) {
            std::ifstream in(goodPath, std::ios::binary);
            std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            if (raw.size() > 20) raw.resize(raw.size() / 2);
            std::ofstream out(badPath, std::ios::binary | std::ios::trunc);
            out.write(raw.data(), static_cast<std::streamsize>(raw.size()));
            out.close();
            Scene corrupt;
            std::string cErr;
            ok = !SceneSerializer::LoadFromFile(corrupt, badPath.string(), cErr);
        }
        record("SceneV18FullRegression", ok,
               ok ? "full v18 roundtrip + truncated file cleanly rejected"
                  : (err.empty() ? "v18 regression check failed" : err));
    }

    // 43. MaterialValidationAndTemplates
    {
        MaterialComponent m{};
        m.baseColor = {std::numeric_limits<float>::quiet_NaN(), 5.0f, -2.0f};
        m.roughness = std::numeric_limits<float>::infinity();
        m.metallic  = 3.0f;
        m.waveSpeed = -5.0f;
        MaterialAsset::ValidateAndNormalize(m);
        bool ok = std::isfinite(m.baseColor[0]) &&
                  std::fabs(m.baseColor[1] - 1.0f) < 1e-4f &&
                  std::fabs(m.baseColor[2] - 0.0f) < 1e-4f &&
                  m.roughness >= 0.04f && m.roughness <= 1.0f &&
                  std::fabs(m.metallic - 1.0f) < 1e-4f &&
                  m.waveSpeed >= 0.0f;

        // Verify any discovered Templates/*/template.json has no legacy Jolt references
        const fs::path tplDir = fs::current_path() / "Templates";
        int checked = 0;
        if (fs::exists(tplDir) && fs::is_directory(tplDir)) {
            for (const auto& entry : fs::directory_iterator(tplDir, ec)) {
                if (!entry.is_directory()) continue;
                const fs::path jsonPath = entry.path() / "template.json";
                if (!fs::exists(jsonPath)) continue;
                std::ifstream in(jsonPath);
                std::string txt((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                std::string lower = txt;
                std::transform(lower.begin(), lower.end(), lower.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lower.find("jolt") != std::string::npos) {
                    ok = false;
                }
                ++checked;
            }
        }
        record("MaterialValidationAndTemplates", ok,
               ok ? ("MaterialAsset NaN/Inf clamp + templates Jolt-free OK (checked=" + std::to_string(checked) + ")")
                  : "material clamp or template Jolt check failed");
    }

    // 44. IntegratedThirdPartyPipelines
    {
        MeshData cube = MeshGenerator::CreateCube();
        MeshOptStats opt{};
        std::vector<std::array<float, 4>> tangents;
        LightmapAtlasResult atlas;
        const bool meshOk = MeshToolkit::OptimizeMesh(cube, &opt) &&
                            MeshToolkit::GenerateTangents(cube, tangents) &&
                            AtlasToolkit::GenerateLightmapAtlas(cube, atlas);

        const std::string payload = "PiEngine-v2027.1.0f34-SelfTest-Payload-PhysX-5.13.0";
        const std::vector<uint8_t> src(payload.begin(), payload.end());
        std::vector<uint8_t> lz4Out, brOut;
        const bool dataOk = DataToolkit::CompressLz4(src, lz4Out) &&
                            DataFormatToolkit::CompressBrotli(src, brOut, 5) &&
                            (DataToolkit::Sha1StringHex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d") &&
                            (CryptoToolkit::Sha256StringHex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

        SqliteDb db;
        const bool dbOk = db.Open(":memory:") && db.EnsureAssetTable() &&
                          db.UpsertAsset("self_test", "Assets/test.glb", "glb", 1024, DataToolkit::HashString64(payload)) &&
                          db.CountAssets() == 1;

        const std::string vs =
            "#version 450\n"
            "layout(location = 0) in vec3 inPos;\n"
            "void main() { gl_Position = vec4(inPos, 1.0); }\n";
        std::vector<uint32_t> spv;
        std::string hlsl, err;
        const bool shaderOk = GlslangCompiler::CompileGlslToSpirv(ShaderStage::Vertex, vs, spv, &err) &&
                              ShaderCrossCompiler::SpirvToHlsl(spv.data(), spv.size(), hlsl, &err, 60);

        const std::vector<float> floorV = {-10.0f, 0.0f, -10.0f, 10.0f, 0.0f, -10.0f, 10.0f, 0.0f, 10.0f, -10.0f, 0.0f, 10.0f};
        const std::vector<int> floorI = {0, 2, 1, 0, 3, 2};
        RecastNavMesh nav;
        std::vector<std::array<float, 3>> path;
        const bool navOk = nav.Build(floorV, floorI) && nav.FindPath({-4.0f, 0.0f, -4.0f}, {4.0f, 0.0f, 4.0f}, path);

        Physics2DWorld p2d(0.0f, -9.81f);
        b2Body* b = p2d.CreateBoxBody(0.0f, 4.0f, 0.5f, 0.5f, true);
        p2d.Step(1.0f / 60.0f);
        std::vector<uint8_t> webmHdr;
        WebmInfo webmInfo{};
        std::vector<float> ltcLut;
        AreaLightLtc::PackInverseMatrixLutRGBA32F(ltcLut);
        const bool ltcOk = (AreaLightLtc::TableSize() >= 32) &&
                           (AreaLightLtc::SampleMagnitudeGGX(0.8f, 0.5f) > 0.0f) &&
                           (ltcLut.size() == static_cast<size_t>(AreaLightLtc::TableSize()) * AreaLightLtc::TableSize() * 4u) &&
                           (AreaLightLtc::EvaluateQuadFormFactor(
                                {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
                                {{{-1.0f, 2.0f, -1.0f}, {1.0f, 2.0f, -1.0f}, {1.0f, 2.0f, 1.0f}, {-1.0f, 2.0f, 1.0f}}},
                                0.5f, true) > 0.05f);
        const bool webmOk = WebmToolkit::CreateMinimalWebmHeader(640, 360, webmHdr) &&
                            WebmToolkit::ProbeWebmInfo(webmHdr.data(), webmHdr.size(), webmInfo) &&
                            webmInfo.width == 640 && webmInfo.height == 360;
        const bool sysOk = (b != nullptr) &&
                           ltcOk &&
                           (UiCacheToolkit::ComputeFlexRowLayout(400.0f, 80.0f, 8.0f, 8.0f, {1.0f, 1.0f}).size() == 2) &&
                           (NetAudioToolkit::RunAsioPostCheck(10) == 37) &&
                           NetAudioToolkit::VerifyVorbisEncoderInit(2, 48000, 0.4f) &&
                           webmOk;

        const bool allOk = meshOk && dataOk && dbOk && shaderOk && navOk && sysOk;
        record("IntegratedThirdPartyPipelines", allOk,
               allOk ? "meshopt+MikkTSpace+xatlas+LZ4+Brotli+SHA1/256+SQLite+glslang/SPIRV-Cross+Recast+Box2D+Yoga+Asio+vorbis+LTC+WebM OK"
                     : "one or more integrated third-party pipelines failed");
    }

    fs::remove_all(tmpDir, ec);
    return report;
}

} // namespace Pi
