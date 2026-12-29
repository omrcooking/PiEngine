#include "Core/UsdLoader.hpp"
#include "Core/Logger.hpp"
#include "Core/ModelLoader.hpp"
#include "UsdBridge/PiOpenUsdBridge.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <string_view>
#include <vector>

namespace Pi {

namespace {

using FnGetVersion = const char* (*)();
using FnRegisterPlugins = int (*)(const char*);
using FnLoadMergedMesh = int (*)(const char*, PiUsdMeshBuffer*, char*, int);
using FnFreeMesh = void (*)(PiUsdMeshBuffer*);
using FnImportStage = int (*)(const char*, PiUsdStageImportResult*, char*, int);
using FnFreeStage = void (*)(PiUsdStageImportResult*);
using FnExportStage = int (*)(const char*, const PiUsdExportEntity*, uint32_t, const PiUsdExportLight*, uint32_t, char*, int);

struct BridgeApi {
    std::mutex mtx;
    bool attempted = false;
    bool loaded = false;
    std::string version = "unavailable";
    std::string lastError;
#ifdef _WIN32
    HMODULE dll = nullptr;
#endif
    FnGetVersion getVersion = nullptr;
    FnRegisterPlugins registerPlugins = nullptr;
    FnLoadMergedMesh loadMergedMesh = nullptr;
    FnFreeMesh freeMesh = nullptr;
    FnImportStage importStage = nullptr;
    FnFreeStage freeStage = nullptr;
    FnExportStage exportStage = nullptr;
};

BridgeApi& Api() {
    static BridgeApi api;
    return api;
}

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(std::max(0, n)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string GetExeDirUtf8() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0) return {};
    return std::filesystem::path(std::wstring(buf, len)).parent_path().string();
}

std::string FindOpenUsdRoot() {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    const std::string exeDir = GetExeDirUtf8();
    if (!exeDir.empty()) {
        candidates.push_back(fs::path(exeDir) / "OpenUSD");
        candidates.push_back(fs::path(exeDir).parent_path() / "ThirdParty" / "OpenUSD");
    }
#ifdef PI_OPENUSD_DEFAULT_ROOT
    candidates.push_back(fs::path(PI_OPENUSD_DEFAULT_ROOT));
#endif
    std::error_code ec;
    for (const auto& c : candidates) {
        if (fs::exists(c / "lib" / "usd_usd.dll", ec)) {
            return c.string();
        }
    }
    return {};
}
#endif

bool EnsureLoaded() {
    BridgeApi& a = Api();
    std::lock_guard<std::mutex> lock(a.mtx);
    if (a.attempted) return a.loaded;
    a.attempted = true;

#ifdef _WIN32
    const std::string usdRoot = FindOpenUsdRoot();
    if (usdRoot.empty()) {
        a.lastError = "OpenUSD SDK runtime directory not found.";
        return false;
    }

    const std::filesystem::path rootPath(usdRoot);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    for (const char* sub : {"lib", "bin", "python", "plugin/usd"}) {
        const auto d = rootPath / sub;
        std::error_code ec;
        if (std::filesystem::exists(d, ec)) {
            AddDllDirectory(d.wstring().c_str());
        }
    }

    // Configure PXR plugin path before DLL initialization
    const std::string pluginPath =
        (rootPath / "lib" / "usd").generic_string() + ";" +
        (rootPath / "plugin" / "usd").generic_string();
    SetEnvironmentVariableW(L"PXR_PLUGINPATH_NAME", Utf8ToWide(pluginPath).c_str());

    // Locate PiOpenUsdBridge.dll beside executable
    const std::filesystem::path bridgePath = std::filesystem::path(GetExeDirUtf8()) / "PiOpenUsdBridge.dll";
    a.dll = LoadLibraryExW(bridgePath.wstring().c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    if (!a.dll) {
        a.dll = LoadLibraryW(bridgePath.wstring().c_str());
    }
    if (!a.dll) {
        a.lastError = "Failed to load PiOpenUsdBridge.dll (error " + std::to_string(GetLastError()) + ").";
        return false;
    }

    a.getVersion      = reinterpret_cast<FnGetVersion>(GetProcAddress(a.dll, "PiUsd_GetVersion"));
    a.registerPlugins = reinterpret_cast<FnRegisterPlugins>(GetProcAddress(a.dll, "PiUsd_RegisterPlugins"));
    a.loadMergedMesh  = reinterpret_cast<FnLoadMergedMesh>(GetProcAddress(a.dll, "PiUsd_LoadMergedMesh"));
    a.freeMesh        = reinterpret_cast<FnFreeMesh>(GetProcAddress(a.dll, "PiUsd_FreeMesh"));
    a.importStage     = reinterpret_cast<FnImportStage>(GetProcAddress(a.dll, "PiUsd_ImportStage"));
    a.freeStage       = reinterpret_cast<FnFreeStage>(GetProcAddress(a.dll, "PiUsd_FreeStage"));
    a.exportStage     = reinterpret_cast<FnExportStage>(GetProcAddress(a.dll, "PiUsd_ExportStage"));

    if (!a.getVersion || !a.loadMergedMesh || !a.freeMesh || !a.importStage || !a.freeStage || !a.exportStage) {
        a.lastError = "PiOpenUsdBridge.dll is missing required exports.";
        return false;
    }

    if (a.registerPlugins) {
        a.registerPlugins((rootPath / "lib" / "usd").generic_string().c_str());
        a.registerPlugins((rootPath / "plugin" / "usd").generic_string().c_str());
    }
    a.version = a.getVersion();
    a.loaded = true;
    return true;
#else
    a.lastError = "OpenUSD bridge currently supports Windows x64.";
    return false;
#endif
}

void CopyMeshBuffer(const PiUsdMeshBuffer& src, MeshData& dst) {
    dst = MeshData{};
    dst.vertices.resize(src.vertexCount);
    for (uint32_t i = 0; i < src.vertexCount; ++i) {
        const auto& v = src.vertices[i];
        dst.vertices[i] = {{v.px, v.py, v.pz}, {v.nx, v.ny, v.nz}, {v.u, v.v}};
    }
    dst.indices.assign(src.indices, src.indices + src.indexCount);
    dst.boundsMin = {src.boundsMin[0], src.boundsMin[1], src.boundsMin[2]};
    dst.boundsMax = {src.boundsMax[0], src.boundsMax[1], src.boundsMax[2]};
}

bool WriteMeshAsObj(const MeshData& mesh, const std::string& objPath, std::string& outError) {
    std::ofstream out(PathFromUtf8(objPath), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to write USD-extracted OBJ: " + objPath;
        return false;
    }
    out << "# Extracted from OpenUSD stage by Pi Engine\n";
    out << std::fixed << std::setprecision(5);
    for (const auto& v : mesh.vertices) {
        out << "v " << v.position[0] << ' ' << v.position[1] << ' ' << (-v.position[2]) << '\n';
        out << "vt " << v.uv[0] << ' ' << (1.0f - v.uv[1]) << '\n';
        out << "vn " << v.normal[0] << ' ' << v.normal[1] << ' ' << (-v.normal[2]) << '\n';
    }
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const uint32_t a = mesh.indices[i + 0] + 1u;
        const uint32_t b = mesh.indices[i + 2] + 1u;
        const uint32_t c = mesh.indices[i + 1] + 1u;
        out << "f " << a << '/' << a << '/' << a << ' '
            << b << '/' << b << '/' << b << ' '
            << c << '/' << c << '/' << c << '\n';
    }
    return true;
}

} // namespace

bool UsdLoader::IsAvailable() {
    return EnsureLoaded();
}

std::string UsdLoader::GetSdkVersion() {
    if (!EnsureLoaded()) return "unavailable";
    return Api().version;
}

bool UsdLoader::LoadMesh(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    if (!EnsureLoaded()) {
        outError = Api().lastError;
        return false;
    }
    PiUsdMeshBuffer buf{};
    char errBuf[512]{};
    if (!Api().loadMergedMesh(filePath.c_str(), &buf, errBuf, static_cast<int>(sizeof(errBuf)))) {
        outError = errBuf[0] ? std::string(errBuf) : ("OpenUSD failed to load mesh: " + filePath);
        return false;
    }
    CopyMeshBuffer(buf, outMesh);
    Api().freeMesh(&buf);
    return !outMesh.vertices.empty() && !outMesh.indices.empty();
}

bool UsdLoader::ImportStageIntoScene(
    const std::string& filePath,
    Scene& scene,
    const std::string& meshExportDir,
    uint32_t& outCreatedCount,
    std::string& outError) {
    outCreatedCount = 0;
    if (!EnsureLoaded()) {
        outError = Api().lastError;
        return false;
    }

    PiUsdStageImportResult res{};
    char errBuf[512]{};
    if (!Api().importStage(filePath.c_str(), &res, errBuf, static_cast<int>(sizeof(errBuf)))) {
        outError = errBuf[0] ? std::string(errBuf) : ("OpenUSD failed to import stage: " + filePath);
        return false;
    }

    std::error_code ec;
    const std::filesystem::path expDir = PathFromUtf8(meshExportDir);
    std::filesystem::create_directories(expDir, ec);

    const std::string stageStem = PathFromUtf8(filePath).stem().string();
    Entity& root = scene.CreateEntity(stageStem.empty() ? "USD_Stage" : stageStem, PrimitiveType::Empty);
    const uint32_t rootId = root.id;
    ++outCreatedCount;

    for (uint32_t i = 0; i < res.primCount; ++i) {
        const PiUsdPrimDesc& pd = res.prims[i];
        const std::string pName = pd.name[0] ? std::string(pd.name) : ("USD_Prim_" + std::to_string(i));
        if (pd.isLight) {
            Entity& le = scene.CreateEntity(pName, PrimitiveType::Empty);
            le.parentId = rootId;
            le.transform.position = {pd.position[0], pd.position[1], pd.position[2]};
            le.transform.rotationDeg = {pd.rotationDeg[0], pd.rotationDeg[1], pd.rotationDeg[2]};
            le.light.enabled = true;
            le.light.type = (pd.lightType == 0) ? LightType::Directional : LightType::Point;
            le.light.color = {pd.lightColor[0], pd.lightColor[1], pd.lightColor[2]};
            le.light.intensity = std::max(0.1f, pd.lightIntensity);
            le.light.castShadows = (pd.lightType == 0);
            if (pd.lightType != 0) le.light.range = 15.0f;
            ++outCreatedCount;
            continue;
        }
        if (pd.mesh.vertexCount == 0 || pd.mesh.indexCount == 0) continue;

        MeshData md;
        CopyMeshBuffer(pd.mesh, md);
        const std::string objFile = (expDir / (stageStem + "_" + pName + "_" + std::to_string(i) + ".obj")).generic_string();
        std::string wErr;
        if (!WriteMeshAsObj(md, objFile, wErr)) continue;

        Entity& me = scene.CreateEntity(pName, PrimitiveType::CustomMesh);
        me.parentId = rootId;
        me.meshPath = objFile;
        me.material.baseColor = {pd.baseColor[0], pd.baseColor[1], pd.baseColor[2]};
        me.material.roughness = std::clamp(pd.roughness, 0.04f, 1.0f);
        me.material.metallic = std::clamp(pd.metallic, 0.0f, 1.0f);
        if (pd.albedoTexturePath[0]) {
            me.material.texturePath = pd.albedoTexturePath;
        }
        ++outCreatedCount;
    }

    Api().freeStage(&res);
    return true;
}

bool UsdLoader::ExportSceneToUsd(const Scene& scene, const std::string& filePath, std::string& outError) {
    if (!EnsureLoaded()) {
        outError = Api().lastError;
        return false;
    }

    struct OwnedEntityData {
        std::string name;
        std::vector<PiUsdVertex> verts;
        std::vector<uint32_t> inds;
        TransformComponent worldTf;
        MaterialComponent mat;
    };
    std::vector<OwnedEntityData> owned;

    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || e.primitive == PrimitiveType::Empty) continue;
        MeshData md;
        if (e.primitive == PrimitiveType::CustomMesh) {
            std::string lErr;
            auto cached = ModelLoader::LoadCached(e.meshPath, lErr);
            if (!cached || cached->vertices.empty() || cached->indices.empty()) continue;
            md = *cached;
        } else {
            md = MeshGenerator::CreatePrimitive(e.primitive);
        }
        if (md.vertices.empty() || md.indices.empty()) continue;

        OwnedEntityData od;
        od.name = e.name;
        od.worldTf = scene.ComputeWorldTransform(e.id);
        od.mat = e.material;
        od.verts.resize(md.vertices.size());
        for (size_t i = 0; i < md.vertices.size(); ++i) {
            const auto& v = md.vertices[i];
            od.verts[i] = {v.position[0], v.position[1], v.position[2], v.normal[0], v.normal[1], v.normal[2], v.uv[0], v.uv[1]};
        }
        od.inds = std::move(md.indices);
        owned.push_back(std::move(od));
    }

    std::vector<PiUsdExportEntity> exportItems;
    exportItems.reserve(owned.size());
    for (const auto& od : owned) {
        PiUsdExportEntity item{};
        item.name = od.name.c_str();
        item.position[0] = od.worldTf.position[0];
        item.position[1] = od.worldTf.position[1];
        item.position[2] = od.worldTf.position[2];
        item.rotationDeg[0] = od.worldTf.rotationDeg[0];
        item.rotationDeg[1] = od.worldTf.rotationDeg[1];
        item.rotationDeg[2] = od.worldTf.rotationDeg[2];
        item.scale[0] = od.worldTf.scale[0];
        item.scale[1] = od.worldTf.scale[1];
        item.scale[2] = od.worldTf.scale[2];
        item.baseColor[0] = od.mat.baseColor[0];
        item.baseColor[1] = od.mat.baseColor[1];
        item.baseColor[2] = od.mat.baseColor[2];
        item.roughness = od.mat.roughness;
        item.metallic = od.mat.metallic;
        item.albedoTexturePath = od.mat.texturePath.empty() ? nullptr : od.mat.texturePath.c_str();
        item.vertices = od.verts.data();
        item.vertexCount = static_cast<uint32_t>(od.verts.size());
        item.indices = od.inds.data();
        item.indexCount = static_cast<uint32_t>(od.inds.size());
        exportItems.push_back(item);
    }

    std::vector<std::string> lightNames;
    std::vector<PiUsdExportLight> exportLights;
    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || !e.light.enabled) continue;
        lightNames.push_back(e.name);
        const auto wt = scene.ComputeWorldTransform(e.id);
        PiUsdExportLight lt{};
        lt.lightType = (e.light.type == LightType::Directional) ? 0 : ((e.light.type == LightType::Spot) ? 2 : 1);
        lt.position[0] = wt.position[0]; lt.position[1] = wt.position[1]; lt.position[2] = wt.position[2];
        lt.rotationDeg[0] = wt.rotationDeg[0]; lt.rotationDeg[1] = wt.rotationDeg[1]; lt.rotationDeg[2] = wt.rotationDeg[2];
        lt.color[0] = e.light.color[0]; lt.color[1] = e.light.color[1]; lt.color[2] = e.light.color[2];
        lt.intensity = e.light.intensity;
        exportLights.push_back(lt);
    }
    for (size_t i = 0; i < exportLights.size(); ++i) {
        exportLights[i].name = lightNames[i].c_str();
    }

    char errBuf[512]{};
    const int ok = Api().exportStage(
        filePath.c_str(),
        exportItems.empty() ? nullptr : exportItems.data(),
        static_cast<uint32_t>(exportItems.size()),
        exportLights.empty() ? nullptr : exportLights.data(),
        static_cast<uint32_t>(exportLights.size()),
        errBuf,
        static_cast<int>(sizeof(errBuf)));
    if (!ok) {
        outError = errBuf[0] ? std::string(errBuf) : ("OpenUSD export failed: " + filePath);
        return false;
    }
    return true;
}

} // namespace Pi
