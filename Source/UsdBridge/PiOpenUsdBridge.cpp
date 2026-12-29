#include "UsdBridge/PiOpenUsdBridge.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/usdGeom/capsule.h>
#include <pxr/usd/usdGeom/cone.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/cylinder.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvar.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdGeom/xformCommonAPI.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/sphereLight.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdShade/tokens.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

void WriteError(char* buf, int bufSize, const std::string& msg) {
    if (!buf || bufSize <= 0) return;
    std::snprintf(buf, static_cast<size_t>(bufSize), "%s", msg.c_str());
}

std::string SanitizeUsdIdent(const char* raw, uint32_t fallbackIdx) {
    std::string out;
    if (raw) {
        for (const char* p = raw; *p; ++p) {
            const unsigned char c = static_cast<unsigned char>(*p);
            if (std::isalnum(c) || c == '_') out.push_back(static_cast<char>(c));
            else out.push_back('_');
        }
    }
    if (out.empty()) out = "Entity_" + std::to_string(fallbackIdx);
    if (std::isdigit(static_cast<unsigned char>(out[0]))) out = "_" + out;
    return out;
}

// Convert OpenUSD stage space -> Pi Engine LH DX12 Y-up meters
pxr::GfVec3d ConvertPointToPiLH(const pxr::GfVec3d& p, bool isZUp, double unitScale) {
    double x = p[0] * unitScale;
    double y = p[1] * unitScale;
    double z = p[2] * unitScale;
    if (isZUp) {
        const double ny = z;
        const double nz = -y;
        y = ny;
        z = nz;
    }
    // RH -> LH by negating Z
    return pxr::GfVec3d(x, y, -z);
}

pxr::GfVec3d ConvertDirToPiLH(const pxr::GfVec3d& d, bool isZUp) {
    double x = d[0], y = d[1], z = d[2];
    if (isZUp) {
        const double ny = z;
        const double nz = -y;
        y = ny;
        z = nz;
    }
    z = -z;
    const double len = std::sqrt(x * x + y * y + z * z);
    if (len > 1e-8) { x /= len; y /= len; z /= len; }
    else { x = 0.0; y = 1.0; z = 0.0; }
    return pxr::GfVec3d(x, y, z);
}

void FinalizeMeshBuffer(const std::vector<PiUsdVertex>& verts, const std::vector<uint32_t>& inds,
                        bool computeNormals, PiUsdMeshBuffer& out) {
    std::memset(&out, 0, sizeof(out));
    if (verts.empty() || inds.empty()) return;

    std::vector<PiUsdVertex> vcopy = verts;
    if (computeNormals) {
        for (auto& v : vcopy) { v.nx = v.ny = v.nz = 0.0f; }
        for (size_t i = 0; i + 2 < inds.size(); i += 3) {
            auto& a = vcopy[inds[i + 0]];
            auto& b = vcopy[inds[i + 1]];
            auto& c = vcopy[inds[i + 2]];
            const float ux = b.px - a.px, uy = b.py - a.py, uz = b.pz - a.pz;
            const float vx = c.px - a.px, vy = c.py - a.py, vz = c.pz - a.pz;
            const float nx = uy * vz - uz * vy;
            const float ny = uz * vx - ux * vz;
            const float nz = ux * vy - uy * vx;
            a.nx += nx; a.ny += ny; a.nz += nz;
            b.nx += nx; b.ny += ny; b.nz += nz;
            c.nx += nx; c.ny += ny; c.nz += nz;
        }
        for (auto& v : vcopy) {
            const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            if (len > 1e-6f) { v.nx /= len; v.ny /= len; v.nz /= len; }
            else { v.nx = 0.0f; v.ny = 1.0f; v.nz = 0.0f; }
        }
    }

    float bmin[3]{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float bmax[3]{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    for (const auto& v : vcopy) {
        bmin[0] = std::min(bmin[0], v.px); bmin[1] = std::min(bmin[1], v.py); bmin[2] = std::min(bmin[2], v.pz);
        bmax[0] = std::max(bmax[0], v.px); bmax[1] = std::max(bmax[1], v.py); bmax[2] = std::max(bmax[2], v.pz);
    }

    out.vertexCount = static_cast<uint32_t>(vcopy.size());
    out.indexCount = static_cast<uint32_t>(inds.size());
    out.vertices = new PiUsdVertex[out.vertexCount];
    out.indices = new uint32_t[out.indexCount];
    std::memcpy(out.vertices, vcopy.data(), out.vertexCount * sizeof(PiUsdVertex));
    std::memcpy(out.indices, inds.data(), out.indexCount * sizeof(uint32_t));
    std::memcpy(out.boundsMin, bmin, sizeof(bmin));
    std::memcpy(out.boundsMax, bmax, sizeof(bmax));
}

bool ExtractPrimvarsUV(const pxr::UsdPrim& prim, pxr::VtArray<pxr::GfVec2f>& outUv, pxr::VtIntArray& outIdx, pxr::TfToken& outInterp) {
    const pxr::UsdGeomPrimvarsAPI pvApi(prim);
    static const char* kCandidates[] = {"st", "UVMap", "uv", "texcoords"};
    for (const char* cname : kCandidates) {
        pxr::UsdGeomPrimvar pv = pvApi.GetPrimvar(pxr::TfToken(cname));
        if (!pv || !pv.HasValue()) continue;
        if (pv.Get(&outUv) && !outUv.empty()) {
            outInterp = pv.GetInterpolation();
            outIdx.clear();
            if (pv.IsIndexed()) {
                pv.GetIndices(&outIdx);
            }
            return true;
        }
    }
    return false;
}

void AppendTransformedTri(std::vector<PiUsdVertex>& verts, std::vector<uint32_t>& inds,
                          const pxr::GfVec3d& p0, const pxr::GfVec3d& p1, const pxr::GfVec3d& p2,
                          const pxr::GfVec2f& uv0, const pxr::GfVec2f& uv1, const pxr::GfVec2f& uv2) {
    const uint32_t base = static_cast<uint32_t>(verts.size());
    verts.push_back({static_cast<float>(p0[0]), static_cast<float>(p0[1]), static_cast<float>(p0[2]), 0, 1, 0, uv0[0], 1.0f - uv0[1]});
    verts.push_back({static_cast<float>(p1[0]), static_cast<float>(p1[1]), static_cast<float>(p1[2]), 0, 1, 0, uv1[0], 1.0f - uv1[1]});
    verts.push_back({static_cast<float>(p2[0]), static_cast<float>(p2[1]), static_cast<float>(p2[2]), 0, 1, 0, uv2[0], 1.0f - uv2[1]});
    inds.push_back(base + 0);
    inds.push_back(base + 2);
    inds.push_back(base + 1);
}

void ExtractUsdMesh(const pxr::UsdGeomMesh& mesh, const pxr::GfMatrix4d& worldXform,
                    bool isZUp, double unitScale, bool applyWorld,
                    std::vector<PiUsdVertex>& outVerts, std::vector<uint32_t>& outInds, bool& outMissingNormals) {
    pxr::VtArray<pxr::GfVec3f> points;
    pxr::VtIntArray faceCounts;
    pxr::VtIntArray faceIndices;
    if (!mesh.GetPointsAttr().Get(&points) || points.empty()) return;
    if (!mesh.GetFaceVertexCountsAttr().Get(&faceCounts) || faceCounts.empty()) return;
    if (!mesh.GetFaceVertexIndicesAttr().Get(&faceIndices) || faceIndices.empty()) return;

    pxr::VtArray<pxr::GfVec3f> normals;
    const bool hasNormals = mesh.GetNormalsAttr().Get(&normals) && !normals.empty();
    const pxr::TfToken normInterp = hasNormals ? mesh.GetNormalsInterpolation() : pxr::TfToken();
    if (!hasNormals) outMissingNormals = true;

    pxr::VtArray<pxr::GfVec2f> uvs;
    pxr::VtIntArray uvIdx;
    pxr::TfToken uvInterp;
    const bool hasUv = ExtractPrimvarsUV(mesh.GetPrim(), uvs, uvIdx, uvInterp);

    pxr::TfToken orient = pxr::UsdGeomTokens->rightHanded;
    mesh.GetOrientationAttr().Get(&orient);
    const bool flipWinding = (orient == pxr::UsdGeomTokens->rightHanded); // RH -> LH flips (0, 2, 1)

    const pxr::GfMatrix4d nMat = worldXform.GetInverse().GetTranspose();

    size_t cursor = 0;
    for (size_t fi = 0; fi < faceCounts.size(); ++fi) {
        const int fCount = faceCounts[fi];
        if (fCount < 3 || cursor + static_cast<size_t>(fCount) > faceIndices.size()) {
            cursor += static_cast<size_t>(std::max(0, fCount));
            continue;
        }
        const uint32_t base = static_cast<uint32_t>(outVerts.size());
        for (int k = 0; k < fCount; ++k) {
            const size_t fvIdx = cursor + static_cast<size_t>(k);
            const int ptIdx = faceIndices[fvIdx];
            if (ptIdx < 0 || static_cast<size_t>(ptIdx) >= points.size()) {
                outVerts.push_back({0, 0, 0, 0, 1, 0, 0, 0});
                continue;
            }
            pxr::GfVec3d p(points[static_cast<size_t>(ptIdx)]);
            if (applyWorld) p = worldXform.Transform(p);
            const pxr::GfVec3d piP = ConvertPointToPiLH(p, isZUp, unitScale);

            pxr::GfVec3d piN(0.0, 1.0, 0.0);
            if (hasNormals) {
                size_t ni = 0;
                if (normInterp == pxr::UsdGeomTokens->faceVarying) ni = fvIdx;
                else if (normInterp == pxr::UsdGeomTokens->vertex) ni = static_cast<size_t>(ptIdx);
                else if (normInterp == pxr::UsdGeomTokens->uniform) ni = fi;
                if (ni < normals.size()) {
                    pxr::GfVec3d n(normals[ni]);
                    if (applyWorld) n = nMat.TransformDir(n);
                    piN = ConvertDirToPiLH(n, isZUp);
                }
            }

            float u = 0.0f, v = 0.0f;
            if (hasUv) {
                size_t ui = 0;
                if (uvInterp == pxr::UsdGeomTokens->faceVarying) ui = fvIdx;
                else if (uvInterp == pxr::UsdGeomTokens->vertex) ui = static_cast<size_t>(ptIdx);
                else if (uvInterp == pxr::UsdGeomTokens->uniform) ui = fi;
                if (!uvIdx.empty() && ui < uvIdx.size() && uvIdx[ui] >= 0) {
                    ui = static_cast<size_t>(uvIdx[ui]);
                }
                if (ui < uvs.size()) {
                    u = uvs[ui][0];
                    v = 1.0f - uvs[ui][1];
                }
            }
            outVerts.push_back({
                static_cast<float>(piP[0]), static_cast<float>(piP[1]), static_cast<float>(piP[2]),
                static_cast<float>(piN[0]), static_cast<float>(piN[1]), static_cast<float>(piN[2]),
                u, v
            });
        }

        for (int k = 1; k + 1 < fCount; ++k) {
            outInds.push_back(base + 0);
            if (flipWinding) {
                outInds.push_back(base + static_cast<uint32_t>(k + 1));
                outInds.push_back(base + static_cast<uint32_t>(k));
            } else {
                outInds.push_back(base + static_cast<uint32_t>(k));
                outInds.push_back(base + static_cast<uint32_t>(k + 1));
            }
        }
        cursor += static_cast<size_t>(fCount);
    }
}

void TessellateCube(double size, const pxr::GfMatrix4d& xform, bool isZUp, double unitScale, bool applyWorld,
                    std::vector<PiUsdVertex>& verts, std::vector<uint32_t>& inds) {
    const double h = size * 0.5;
    auto xf = [&](double x, double y, double z) {
        pxr::GfVec3d p(x, y, z);
        if (applyWorld) p = xform.Transform(p);
        return ConvertPointToPiLH(p, isZUp, unitScale);
    };
    const pxr::GfVec3d c[8]{
        xf(-h, -h,  h), xf( h, -h,  h), xf( h,  h,  h), xf(-h,  h,  h),
        xf(-h, -h, -h), xf( h, -h, -h), xf( h,  h, -h), xf(-h,  h, -h)
    };
    const int faces[6][4]{
        {0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
        {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}
    };
    for (int f = 0; f < 6; ++f) {
        AppendTransformedTri(verts, inds, c[faces[f][0]], c[faces[f][1]], c[faces[f][2]], {0, 0}, {1, 0}, {1, 1});
        AppendTransformedTri(verts, inds, c[faces[f][0]], c[faces[f][2]], c[faces[f][3]], {0, 0}, {1, 1}, {0, 1});
    }
}

void TessellateSphere(double radius, const pxr::GfMatrix4d& xform, bool isZUp, double unitScale, bool applyWorld,
                      std::vector<PiUsdVertex>& verts, std::vector<uint32_t>& inds) {
    constexpr int slices = 24, stacks = 14;
    auto xf = [&](double x, double y, double z) {
        pxr::GfVec3d p(x, y, z);
        if (applyWorld) p = xform.Transform(p);
        return ConvertPointToPiLH(p, isZUp, unitScale);
    };
    for (int st = 0; st < stacks; ++st) {
        const double p0 = -0.5 * kPi + kPi * static_cast<double>(st) / stacks;
        const double p1 = -0.5 * kPi + kPi * static_cast<double>(st + 1) / stacks;
        for (int sl = 0; sl < slices; ++sl) {
            const double t0 = 2.0 * kPi * static_cast<double>(sl) / slices;
            const double t1 = 2.0 * kPi * static_cast<double>(sl + 1) / slices;
            const auto a = xf(radius * std::cos(p0) * std::cos(t0), radius * std::sin(p0), radius * std::cos(p0) * std::sin(t0));
            const auto b = xf(radius * std::cos(p0) * std::cos(t1), radius * std::sin(p0), radius * std::cos(p0) * std::sin(t1));
            const auto c = xf(radius * std::cos(p1) * std::cos(t1), radius * std::sin(p1), radius * std::cos(p1) * std::sin(t1));
            const auto d = xf(radius * std::cos(p1) * std::cos(t0), radius * std::sin(p1), radius * std::cos(p1) * std::sin(t0));
            AppendTransformedTri(verts, inds, a, b, c, {0, 0}, {1, 0}, {1, 1});
            AppendTransformedTri(verts, inds, a, c, d, {0, 0}, {1, 1}, {0, 1});
        }
    }
}

void TessellateCylinderOrCone(double rBot, double rTop, double height, const pxr::GfMatrix4d& xform,
                              bool isZUp, double unitScale, bool applyWorld,
                              std::vector<PiUsdVertex>& verts, std::vector<uint32_t>& inds) {
    constexpr int segs = 20;
    const double hy = height * 0.5;
    auto xf = [&](double x, double y, double z) {
        pxr::GfVec3d p(x, y, z);
        if (applyWorld) p = xform.Transform(p);
        return ConvertPointToPiLH(p, isZUp, unitScale);
    };
    const auto botC = xf(0, -hy, 0);
    const auto topC = xf(0,  hy, 0);
    for (int i = 0; i < segs; ++i) {
        const double t0 = 2.0 * kPi * static_cast<double>(i) / segs;
        const double t1 = 2.0 * kPi * static_cast<double>(i + 1) / segs;
        const auto b0 = xf(rBot * std::cos(t0), -hy, rBot * std::sin(t0));
        const auto b1 = xf(rBot * std::cos(t1), -hy, rBot * std::sin(t1));
        const auto u0 = xf(rTop * std::cos(t0),  hy, rTop * std::sin(t0));
        const auto u1 = xf(rTop * std::cos(t1),  hy, rTop * std::sin(t1));
        AppendTransformedTri(verts, inds, b0, b1, u1, {0, 0}, {1, 0}, {1, 1});
        AppendTransformedTri(verts, inds, b0, u1, u0, {0, 0}, {1, 1}, {0, 1});
        AppendTransformedTri(verts, inds, botC, b1, b0, {0.5f, 0.5f}, {1, 0}, {0, 0});
        if (rTop > 1e-5) {
            AppendTransformedTri(verts, inds, topC, u0, u1, {0.5f, 0.5f}, {0, 1}, {1, 1});
        }
    }
}

void ExtractBoundMaterial(const pxr::UsdPrim& prim, float outCol[3], float& outRough, float& outMetal, char outTexPath[512]) {
    outCol[0] = 0.78f; outCol[1] = 0.80f; outCol[2] = 0.84f;
    outRough = 0.45f; outMetal = 0.10f;
    if (outTexPath) outTexPath[0] = '\0';
    const pxr::UsdShadeMaterialBindingAPI bindApi(prim);
    const pxr::UsdShadeMaterial mat = bindApi.ComputeBoundMaterial();
    if (!mat) return;
    const pxr::UsdShadeShader surf = mat.ComputeSurfaceSource();
    if (!surf) return;
    if (const auto in = surf.GetInput(pxr::TfToken("diffuseColor"))) {
        pxr::GfVec3f col;
        if (in.Get(&col)) {
            outCol[0] = col[0]; outCol[1] = col[1]; outCol[2] = col[2];
        }
        pxr::UsdShadeConnectableAPI src;
        pxr::TfToken srcName;
        pxr::UsdShadeAttributeType srcType;
        if (outTexPath && in.GetConnectedSource(&src, &srcName, &srcType)) {
            const pxr::UsdShadeShader texShader(src.GetPrim());
            if (texShader) {
                if (const auto fileIn = texShader.GetInput(pxr::TfToken("file"))) {
                    pxr::SdfAssetPath assetPath;
                    if (fileIn.Get(&assetPath)) {
                        const std::string resolved = assetPath.GetResolvedPath().empty()
                            ? assetPath.GetAssetPath()
                            : assetPath.GetResolvedPath();
                        if (!resolved.empty()) {
                            std::snprintf(outTexPath, 512, "%s", resolved.c_str());
                        }
                    }
                }
            }
        }
    }
    if (const auto in = surf.GetInput(pxr::TfToken("roughness"))) {
        in.Get(&outRough);
    }
    if (const auto in = surf.GetInput(pxr::TfToken("metallic"))) {
        in.Get(&outMetal);
    }
}

bool ExtractGprimGeometry(const pxr::UsdPrim& prim, const pxr::GfMatrix4d& xform,
                          bool isZUp, double unitScale, bool applyWorld,
                          std::vector<PiUsdVertex>& outVerts, std::vector<uint32_t>& outInds,
                          bool& outMissingNormals) {
    if (prim.IsA<pxr::UsdGeomMesh>()) {
        ExtractUsdMesh(pxr::UsdGeomMesh(prim), xform, isZUp, unitScale, applyWorld, outVerts, outInds, outMissingNormals);
        return !outVerts.empty() && !outInds.empty();
    }
    if (prim.IsA<pxr::UsdGeomCube>()) {
        double sz = 2.0;
        pxr::UsdGeomCube(prim).GetSizeAttr().Get(&sz);
        TessellateCube(sz, xform, isZUp, unitScale, applyWorld, outVerts, outInds);
        outMissingNormals = true;
        return true;
    }
    if (prim.IsA<pxr::UsdGeomSphere>()) {
        double r = 1.0;
        pxr::UsdGeomSphere(prim).GetRadiusAttr().Get(&r);
        TessellateSphere(r, xform, isZUp, unitScale, applyWorld, outVerts, outInds);
        outMissingNormals = true;
        return true;
    }
    if (prim.IsA<pxr::UsdGeomCylinder>()) {
        double r = 1.0, h = 2.0;
        pxr::UsdGeomCylinder cyl(prim);
        cyl.GetRadiusAttr().Get(&r);
        cyl.GetHeightAttr().Get(&h);
        TessellateCylinderOrCone(r, r, h, xform, isZUp, unitScale, applyWorld, outVerts, outInds);
        outMissingNormals = true;
        return true;
    }
    if (prim.IsA<pxr::UsdGeomCone>()) {
        double r = 1.0, h = 2.0;
        pxr::UsdGeomCone cone(prim);
        cone.GetRadiusAttr().Get(&r);
        cone.GetHeightAttr().Get(&h);
        TessellateCylinderOrCone(r, 0.0, h, xform, isZUp, unitScale, applyWorld, outVerts, outInds);
        outMissingNormals = true;
        return true;
    }
    if (prim.IsA<pxr::UsdGeomCapsule>()) {
        double r = 0.5, h = 1.0;
        pxr::UsdGeomCapsule cap(prim);
        cap.GetRadiusAttr().Get(&r);
        cap.GetHeightAttr().Get(&h);
        TessellateCylinderOrCone(r, r, h + r * 2.0, xform, isZUp, unitScale, applyWorld, outVerts, outInds);
        outMissingNormals = true;
        return true;
    }
    return false;
}

} // namespace

extern "C" {

PI_USD_API const char* PiUsd_GetVersion() {
    static std::string versionStr =
        "OpenUSD " + std::to_string(PXR_MAJOR_VERSION) + "." +
        std::to_string(PXR_MINOR_VERSION) + "." +
        std::to_string(PXR_PATCH_VERSION) +
        " (PXR " + std::to_string(PXR_VERSION) + ")";
    return versionStr.c_str();
}

PI_USD_API int PiUsd_RegisterPlugins(const char* pluginDirUtf8) {
    if (!pluginDirUtf8 || !pluginDirUtf8[0]) return 0;
    try {
        pxr::PlugRegistry::GetInstance().RegisterPlugins(std::string(pluginDirUtf8));
        return 1;
    } catch (...) {
        return 0;
    }
}

PI_USD_API int PiUsd_LoadMergedMesh(const char* filePathUtf8, PiUsdMeshBuffer* outMesh, char* errBuf, int errBufSize) {
    if (!outMesh) { WriteError(errBuf, errBufSize, "Null output mesh pointer."); return 0; }
    std::memset(outMesh, 0, sizeof(*outMesh));
    if (!filePathUtf8 || !filePathUtf8[0]) { WriteError(errBuf, errBufSize, "Empty USD file path."); return 0; }

    try {
        pxr::UsdStageRefPtr stage = pxr::UsdStage::Open(std::string(filePathUtf8));
        if (!stage) {
            WriteError(errBuf, errBufSize, std::string("OpenUSD failed to open stage: ") + filePathUtf8);
            return 0;
        }
        const bool isZUp = (pxr::UsdGeomGetStageUpAxis(stage) == pxr::UsdGeomTokens->z);
        const double mpu = pxr::UsdGeomGetStageMetersPerUnit(stage);
        const double unitScale = (mpu > 1e-6) ? mpu : 1.0;

        pxr::UsdGeomXformCache xfCache;
        std::vector<PiUsdVertex> verts;
        std::vector<uint32_t> inds;
        bool missingNormals = false;

        for (const pxr::UsdPrim& prim : stage->Traverse()) {
            if (!prim.IsActive()) continue;
            const pxr::GfMatrix4d world = xfCache.GetLocalToWorldTransform(prim);
            std::vector<PiUsdVertex> pVerts;
            std::vector<uint32_t> pInds;
            bool pMissing = false;
            if (ExtractGprimGeometry(prim, world, isZUp, unitScale, true, pVerts, pInds, pMissing)) {
                const uint32_t base = static_cast<uint32_t>(verts.size());
                verts.insert(verts.end(), pVerts.begin(), pVerts.end());
                for (uint32_t idx : pInds) inds.push_back(base + idx);
                if (pMissing) missingNormals = true;
            }
        }

        if (verts.empty() || inds.empty()) {
            WriteError(errBuf, errBufSize, std::string("OpenUSD stage contains no mesh geometry: ") + filePathUtf8);
            return 0;
        }

        FinalizeMeshBuffer(verts, inds, missingNormals, *outMesh);
        return 1;
    } catch (const std::exception& ex) {
        WriteError(errBuf, errBufSize, std::string("OpenUSD exception: ") + ex.what());
        return 0;
    } catch (...) {
        WriteError(errBuf, errBufSize, "Unknown OpenUSD exception.");
        return 0;
    }
}

PI_USD_API void PiUsd_FreeMesh(PiUsdMeshBuffer* mesh) {
    if (!mesh) return;
    delete[] mesh->vertices;
    delete[] mesh->indices;
    std::memset(mesh, 0, sizeof(*mesh));
}

PI_USD_API int PiUsd_ImportStage(const char* filePathUtf8, PiUsdStageImportResult* outStage, char* errBuf, int errBufSize) {
    if (!outStage) { WriteError(errBuf, errBufSize, "Null output stage pointer."); return 0; }
    std::memset(outStage, 0, sizeof(*outStage));
    if (!filePathUtf8 || !filePathUtf8[0]) { WriteError(errBuf, errBufSize, "Empty USD file path."); return 0; }

    std::vector<PiUsdPrimDesc> prims;
    struct PrimCleanup {
        std::vector<PiUsdPrimDesc>& list;
        bool active = true;
        ~PrimCleanup() {
            if (active) {
                for (auto& pd : list) PiUsd_FreeMesh(&pd.mesh);
            }
        }
    } primCleanup{prims, true};

    try {
        pxr::UsdStageRefPtr stage = pxr::UsdStage::Open(std::string(filePathUtf8));
        if (!stage) {
            WriteError(errBuf, errBufSize, std::string("OpenUSD failed to open stage: ") + filePathUtf8);
            return 0;
        }
        const bool isZUp = (pxr::UsdGeomGetStageUpAxis(stage) == pxr::UsdGeomTokens->z);
        const double mpu = pxr::UsdGeomGetStageMetersPerUnit(stage);
        const double unitScale = (mpu > 1e-6) ? mpu : 1.0;

        pxr::UsdGeomXformCache xfCache;

        for (const pxr::UsdPrim& prim : stage->Traverse()) {
            if (!prim.IsActive()) continue;
            if (prim.IsA<pxr::UsdLuxDistantLight>() || prim.IsA<pxr::UsdLuxSphereLight>()) {
                PiUsdPrimDesc pd{};
                std::snprintf(pd.name, sizeof(pd.name), "%s", prim.GetName().GetText());
                pd.isLight = 1;
                pd.scale[0] = pd.scale[1] = pd.scale[2] = 1.0f;
                const pxr::GfMatrix4d world = xfCache.GetLocalToWorldTransform(prim);
                const pxr::GfVec3d p = ConvertPointToPiLH(world.ExtractTranslation(), isZUp, unitScale);
                pd.position[0] = static_cast<float>(p[0]);
                pd.position[1] = static_cast<float>(p[1]);
                pd.position[2] = static_cast<float>(p[2]);
                pxr::GfVec3f col(1.0f, 1.0f, 1.0f);
                float intensity = 1.0f;
                if (prim.IsA<pxr::UsdLuxDistantLight>()) {
                    pd.lightType = 0;
                    pxr::UsdLuxDistantLight dl(prim);
                    dl.GetColorAttr().Get(&col);
                    dl.GetIntensityAttr().Get(&intensity);
                    // Recover pitch/yaw from transformed -Z light axis (RH -> LH)
                    const pxr::GfVec3d rhDir = world.TransformDir(pxr::GfVec3d(0.0, 0.0, -1.0));
                    const pxr::GfVec3d lhDir = ConvertDirToPiLH(rhDir, isZUp);
                    const double horiz = std::sqrt(lhDir[0] * lhDir[0] + lhDir[2] * lhDir[2]);
                    constexpr double kRad2Deg = 180.0 / kPi;
                    pd.rotationDeg[0] = static_cast<float>(std::atan2(lhDir[1], std::max(1e-6, horiz)) * kRad2Deg);
                    pd.rotationDeg[1] = static_cast<float>(std::atan2(-lhDir[0], -lhDir[2]) * kRad2Deg);
                    pd.rotationDeg[2] = 0.0f;
                } else {
                    pd.lightType = 1;
                    pxr::UsdLuxSphereLight sl(prim);
                    sl.GetColorAttr().Get(&col);
                    sl.GetIntensityAttr().Get(&intensity);
                }
                pd.lightColor[0] = col[0]; pd.lightColor[1] = col[1]; pd.lightColor[2] = col[2];
                pd.lightIntensity = intensity;
                prims.push_back(pd);
                continue;
            }

            std::vector<PiUsdVertex> verts;
            std::vector<uint32_t> inds;
            bool missingNormals = false;
            const pxr::GfMatrix4d world = xfCache.GetLocalToWorldTransform(prim);
            if (ExtractGprimGeometry(prim, world, isZUp, unitScale, true, verts, inds, missingNormals)) {
                PiUsdPrimDesc pd{};
                std::snprintf(pd.name, sizeof(pd.name), "%s", prim.GetName().GetText());
                pd.scale[0] = pd.scale[1] = pd.scale[2] = 1.0f;
                ExtractBoundMaterial(prim, pd.baseColor, pd.roughness, pd.metallic, pd.albedoTexturePath);
                FinalizeMeshBuffer(verts, inds, missingNormals, pd.mesh);
                prims.push_back(pd);
            }
        }

        if (!prims.empty()) {
            outStage->primCount = static_cast<uint32_t>(prims.size());
            outStage->prims = new PiUsdPrimDesc[outStage->primCount];
            std::memcpy(outStage->prims, prims.data(), outStage->primCount * sizeof(PiUsdPrimDesc));
        }
        primCleanup.active = false;
        return 1;
    } catch (const std::exception& ex) {
        WriteError(errBuf, errBufSize, std::string("OpenUSD stage import exception: ") + ex.what());
        return 0;
    } catch (...) {
        WriteError(errBuf, errBufSize, "Unknown OpenUSD stage import exception.");
        return 0;
    }
}

PI_USD_API void PiUsd_FreeStage(PiUsdStageImportResult* stage) {
    if (!stage) return;
    for (uint32_t i = 0; i < stage->primCount; ++i) {
        PiUsd_FreeMesh(&stage->prims[i].mesh);
    }
    delete[] stage->prims;
    std::memset(stage, 0, sizeof(*stage));
}

PI_USD_API int PiUsd_ExportStage(const char* filePathUtf8, const PiUsdExportEntity* entities, uint32_t entityCount, const PiUsdExportLight* lights, uint32_t lightCount, char* errBuf, int errBufSize) {
    if (!filePathUtf8 || !filePathUtf8[0]) { WriteError(errBuf, errBufSize, "Empty USD export path."); return 0; }
    try {
        // Remove existing layer file so CreateNew always writes a fresh stage cleanly.
        std::remove(filePathUtf8);
        pxr::UsdStageRefPtr stage = pxr::UsdStage::CreateNew(std::string(filePathUtf8));
        if (!stage) {
            WriteError(errBuf, errBufSize, std::string("OpenUSD failed to create stage: ") + filePathUtf8);
            return 0;
        }
        pxr::UsdGeomSetStageUpAxis(stage, pxr::UsdGeomTokens->y);
        pxr::UsdGeomSetStageMetersPerUnit(stage, 1.0);

        const pxr::SdfPath worldPath("/World");
        pxr::UsdGeomXform worldXf = pxr::UsdGeomXform::Define(stage, worldPath);
        stage->SetDefaultPrim(worldXf.GetPrim());

        const pxr::SdfPath looksPath("/World/Looks");
        pxr::UsdGeomXform::Define(stage, looksPath);

        std::unordered_set<std::string> usedNames;
        for (uint32_t i = 0; i < entityCount; ++i) {
            const PiUsdExportEntity& ent = entities[i];
            if (!ent.vertices || ent.vertexCount == 0 || !ent.indices || ent.indexCount < 3) continue;

            std::string base = SanitizeUsdIdent(ent.name, i);
            std::string uniq = base;
            uint32_t suffix = 2;
            while (usedNames.count(uniq)) {
                uniq = base + "_" + std::to_string(suffix++);
            }
            usedNames.insert(uniq);

            const pxr::SdfPath meshPath = worldPath.AppendChild(pxr::TfToken(uniq));
            pxr::UsdGeomMesh usdMesh = pxr::UsdGeomMesh::Define(stage, meshPath);

            // Convert LH -> RH (negate Z, flip V, reverse triangle indices)
            pxr::VtArray<pxr::GfVec3f> pts(ent.vertexCount);
            pxr::VtArray<pxr::GfVec3f> norms(ent.vertexCount);
            pxr::VtArray<pxr::GfVec2f> uvs(ent.vertexCount);
            for (uint32_t vi = 0; vi < ent.vertexCount; ++vi) {
                const auto& v = ent.vertices[vi];
                pts[vi] = pxr::GfVec3f(v.px, v.py, -v.pz);
                norms[vi] = pxr::GfVec3f(v.nx, v.ny, -v.nz);
                uvs[vi] = pxr::GfVec2f(v.u, 1.0f - v.v);
            }
            const uint32_t triCount = ent.indexCount / 3;
            pxr::VtIntArray counts(triCount, 3);
            pxr::VtIntArray indices(triCount * 3);
            for (uint32_t ti = 0; ti < triCount; ++ti) {
                indices[ti * 3 + 0] = static_cast<int>(ent.indices[ti * 3 + 0]);
                indices[ti * 3 + 1] = static_cast<int>(ent.indices[ti * 3 + 2]);
                indices[ti * 3 + 2] = static_cast<int>(ent.indices[ti * 3 + 1]);
            }

            usdMesh.GetPointsAttr().Set(pts);
            usdMesh.GetNormalsAttr().Set(norms);
            usdMesh.SetNormalsInterpolation(pxr::UsdGeomTokens->vertex);
            usdMesh.GetFaceVertexCountsAttr().Set(counts);
            usdMesh.GetFaceVertexIndicesAttr().Set(indices);
            usdMesh.GetOrientationAttr().Set(pxr::UsdGeomTokens->rightHanded);

            pxr::UsdGeomPrimvarsAPI pvApi(usdMesh);
            pxr::UsdGeomPrimvar st = pvApi.CreatePrimvar(pxr::TfToken("st"), pxr::SdfValueTypeNames->TexCoord2fArray, pxr::UsdGeomTokens->vertex);
            st.Set(uvs);

            pxr::UsdGeomXformCommonAPI xfApi(usdMesh);
            xfApi.SetTranslate(pxr::GfVec3d(ent.position[0], ent.position[1], -ent.position[2]));
            xfApi.SetRotate(pxr::GfVec3f(ent.rotationDeg[0], -ent.rotationDeg[1], -ent.rotationDeg[2]));
            xfApi.SetScale(pxr::GfVec3f(ent.scale[0], ent.scale[1], ent.scale[2]));

            // Bind UsdPreviewSurface material (+ optional UsdUVTexture albedo map)
            const pxr::SdfPath matPath = looksPath.AppendChild(pxr::TfToken(uniq + "_Mat"));
            pxr::UsdShadeMaterial mat = pxr::UsdShadeMaterial::Define(stage, matPath);
            pxr::UsdShadeShader pbr = pxr::UsdShadeShader::Define(stage, matPath.AppendChild(pxr::TfToken("PreviewSurface")));
            pbr.CreateIdAttr(pxr::VtValue(pxr::TfToken("UsdPreviewSurface")));
            if (ent.albedoTexturePath && ent.albedoTexturePath[0]) {
                pxr::UsdShadeShader stReader = pxr::UsdShadeShader::Define(stage, matPath.AppendChild(pxr::TfToken("stReader")));
                stReader.CreateIdAttr(pxr::VtValue(pxr::TfToken("UsdPrimvarReader_float2")));
                stReader.CreateInput(pxr::TfToken("varname"), pxr::SdfValueTypeNames->Token).Set(pxr::TfToken("st"));
                pxr::UsdShadeShader tex = pxr::UsdShadeShader::Define(stage, matPath.AppendChild(pxr::TfToken("DiffuseTex")));
                tex.CreateIdAttr(pxr::VtValue(pxr::TfToken("UsdUVTexture")));
                tex.CreateInput(pxr::TfToken("file"), pxr::SdfValueTypeNames->Asset).Set(pxr::SdfAssetPath(ent.albedoTexturePath));
                tex.CreateInput(pxr::TfToken("st"), pxr::SdfValueTypeNames->Float2).ConnectToSource(stReader.ConnectableAPI(), pxr::TfToken("result"));
                pbr.CreateInput(pxr::TfToken("diffuseColor"), pxr::SdfValueTypeNames->Color3f).ConnectToSource(tex.ConnectableAPI(), pxr::TfToken("rgb"));
            } else {
                pbr.CreateInput(pxr::TfToken("diffuseColor"), pxr::SdfValueTypeNames->Color3f).Set(
                    pxr::GfVec3f(ent.baseColor[0], ent.baseColor[1], ent.baseColor[2]));
            }
            pbr.CreateInput(pxr::TfToken("roughness"), pxr::SdfValueTypeNames->Float).Set(ent.roughness);
            pbr.CreateInput(pxr::TfToken("metallic"), pxr::SdfValueTypeNames->Float).Set(ent.metallic);
            mat.CreateSurfaceOutput().ConnectToSource(pbr.ConnectableAPI(), pxr::TfToken("surface"));
            pxr::UsdShadeMaterialBindingAPI::Apply(usdMesh.GetPrim()).Bind(mat);
        }

        // Export scene lights (UsdLuxDistantLight / UsdLuxSphereLight)
        if (lights && lightCount > 0) {
            const pxr::SdfPath lightsPath("/World/Lights");
            pxr::UsdGeomXform::Define(stage, lightsPath);
            std::unordered_set<std::string> usedLightNames;
            for (uint32_t li = 0; li < lightCount; ++li) {
                const PiUsdExportLight& lt = lights[li];
                std::string base = SanitizeUsdIdent(lt.name, li);
                std::string uniq = base;
                uint32_t suffix = 2;
                while (usedLightNames.count(uniq)) uniq = base + "_" + std::to_string(suffix++);
                usedLightNames.insert(uniq);
                const pxr::SdfPath lp = lightsPath.AppendChild(pxr::TfToken(uniq));
                if (lt.lightType == 0) {
                    pxr::UsdLuxDistantLight dl = pxr::UsdLuxDistantLight::Define(stage, lp);
                    dl.CreateColorAttr().Set(pxr::GfVec3f(lt.color[0], lt.color[1], lt.color[2]));
                    dl.CreateIntensityAttr().Set(lt.intensity);
                    pxr::UsdGeomXformCommonAPI xf(dl);
                    xf.SetRotate(pxr::GfVec3f(lt.rotationDeg[0], -lt.rotationDeg[1], -lt.rotationDeg[2]));
                } else {
                    pxr::UsdLuxSphereLight sl = pxr::UsdLuxSphereLight::Define(stage, lp);
                    sl.CreateColorAttr().Set(pxr::GfVec3f(lt.color[0], lt.color[1], lt.color[2]));
                    sl.CreateIntensityAttr().Set(lt.intensity);
                    sl.CreateRadiusAttr().Set(0.25f);
                    pxr::UsdGeomXformCommonAPI xf(sl);
                    xf.SetTranslate(pxr::GfVec3d(lt.position[0], lt.position[1], -lt.position[2]));
                }
            }
        }

        if (!stage->GetRootLayer()->Save()) {
            WriteError(errBuf, errBufSize, std::string("OpenUSD failed to save stage: ") + filePathUtf8);
            return 0;
        }
        return 1;
    } catch (const std::exception& ex) {
        WriteError(errBuf, errBufSize, std::string("OpenUSD export exception: ") + ex.what());
        return 0;
    } catch (...) {
        WriteError(errBuf, errBufSize, "Unknown OpenUSD export exception.");
        return 0;
    }
}

} // extern "C"
