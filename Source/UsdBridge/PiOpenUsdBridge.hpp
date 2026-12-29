#pragma once

#include <cstdint>

#if defined(_WIN32)
#  if defined(PI_USD_BRIDGE_EXPORTS)
#    define PI_USD_API __declspec(dllexport)
#  else
#    define PI_USD_API __declspec(dllimport)
#  endif
#else
#  define PI_USD_API
#endif

extern "C" {

struct PiUsdVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct PiUsdMeshBuffer {
    PiUsdVertex* vertices;
    uint32_t vertexCount;
    uint32_t* indices;
    uint32_t indexCount;
    float boundsMin[3];
    float boundsMax[3];
};

struct PiUsdPrimDesc {
    char name[128];
    float position[3];
    float rotationDeg[3];
    float scale[3];
    float baseColor[3];
    float roughness;
    float metallic;
    char albedoTexturePath[512];
    PiUsdMeshBuffer mesh;
    int32_t isLight;
    int32_t lightType; // 0 = Directional, 1 = Point, 2 = Spot
    float lightColor[3];
    float lightIntensity;
};

struct PiUsdStageImportResult {
    PiUsdPrimDesc* prims;
    uint32_t primCount;
};

struct PiUsdExportEntity {
    const char* name;
    float position[3];
    float rotationDeg[3];
    float scale[3];
    float baseColor[3];
    float roughness;
    float metallic;
    const char* albedoTexturePath;
    const PiUsdVertex* vertices;
    uint32_t vertexCount;
    const uint32_t* indices;
    uint32_t indexCount;
};

struct PiUsdExportLight {
    const char* name;
    int32_t lightType; // 0 = Directional, 1 = Point, 2 = Spot
    float position[3];
    float rotationDeg[3];
    float color[3];
    float intensity;
};

PI_USD_API const char* PiUsd_GetVersion();
PI_USD_API int PiUsd_RegisterPlugins(const char* pluginDirUtf8);
PI_USD_API int PiUsd_LoadMergedMesh(const char* filePathUtf8, PiUsdMeshBuffer* outMesh, char* errBuf, int errBufSize);
PI_USD_API void PiUsd_FreeMesh(PiUsdMeshBuffer* mesh);
PI_USD_API int PiUsd_ImportStage(const char* filePathUtf8, PiUsdStageImportResult* outStage, char* errBuf, int errBufSize);
PI_USD_API void PiUsd_FreeStage(PiUsdStageImportResult* stage);
PI_USD_API int PiUsd_ExportStage(const char* filePathUtf8, const PiUsdExportEntity* entities, uint32_t entityCount, const PiUsdExportLight* lights, uint32_t lightCount, char* errBuf, int errBufSize);

} // extern "C"
