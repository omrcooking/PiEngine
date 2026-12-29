#include "Core/MeshCompressor.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "draco/compression/decode.h"
#include "draco/compression/encode.h"
#include "draco/core/decoder_buffer.h"
#include "draco/core/encoder_buffer.h"
#include "draco/mesh/mesh.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>

namespace Pi {

namespace {

void RecomputeBounds(MeshData& mesh) {
    if (mesh.vertices.empty()) {
        mesh.boundsMin = {0.0f, 0.0f, 0.0f};
        mesh.boundsMax = {0.0f, 0.0f, 0.0f};
        return;
    }
    mesh.boundsMin = mesh.vertices[0].position;
    mesh.boundsMax = mesh.vertices[0].position;
    for (const auto& v : mesh.vertices) {
        for (int i = 0; i < 3; ++i) {
            if (v.position[i] < mesh.boundsMin[i]) mesh.boundsMin[i] = v.position[i];
            if (v.position[i] > mesh.boundsMax[i]) mesh.boundsMax[i] = v.position[i];
        }
    }
}

void ComputeFlatNormalsIfMissing(MeshData& mesh) {
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        auto& a = mesh.vertices[mesh.indices[i + 0]];
        auto& b = mesh.vertices[mesh.indices[i + 1]];
        auto& c = mesh.vertices[mesh.indices[i + 2]];

        const float ux = b.position[0] - a.position[0];
        const float uy = b.position[1] - a.position[1];
        const float uz = b.position[2] - a.position[2];
        const float vx = c.position[0] - a.position[0];
        const float vy = c.position[1] - a.position[1];
        const float vz = c.position[2] - a.position[2];

        float nx = uy * vz - uz * vy;
        float ny = uz * vx - ux * vz;
        float nz = ux * vy - uy * vx;
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len > 1e-8f) {
            nx /= len;
            ny /= len;
            nz /= len;
        } else {
            nx = 0.0f; ny = 1.0f; nz = 0.0f;
        }
        a.normal = {nx, ny, nz};
        b.normal = {nx, ny, nz};
        c.normal = {nx, ny, nz};
    }
}

} // namespace

bool MeshCompressor::CompressMesh(
    const MeshData& mesh,
    std::vector<uint8_t>& outBytes,
    DracoStats& outStats,
    std::string& outError,
    int quantPosBits,
    int quantNormalBits,
    int quantUvBits,
    int speed) {
    outBytes.clear();
    outStats = DracoStats{};

    if (mesh.vertices.empty() || mesh.indices.size() < 3) {
        outError = "Cannot compress empty mesh with Draco.";
        return false;
    }

    draco::Mesh dracoMesh;
    const uint32_t numVerts = static_cast<uint32_t>(mesh.vertices.size());
    const uint32_t numFaces = static_cast<uint32_t>(mesh.indices.size() / 3);
    dracoMesh.set_num_points(numVerts);
    dracoMesh.SetNumFaces(numFaces);

    draco::GeometryAttribute posAttr;
    posAttr.Init(draco::GeometryAttribute::POSITION, nullptr, 3, draco::DT_FLOAT32, false, 12, 0);
    const int posAttId = dracoMesh.AddAttribute(posAttr, true, numVerts);

    draco::GeometryAttribute normAttr;
    normAttr.Init(draco::GeometryAttribute::NORMAL, nullptr, 3, draco::DT_FLOAT32, false, 12, 0);
    const int normAttId = dracoMesh.AddAttribute(normAttr, true, numVerts);

    draco::GeometryAttribute uvAttr;
    uvAttr.Init(draco::GeometryAttribute::TEX_COORD, nullptr, 2, draco::DT_FLOAT32, false, 8, 0);
    const int uvAttId = dracoMesh.AddAttribute(uvAttr, true, numVerts);

    for (uint32_t i = 0; i < numVerts; ++i) {
        const MeshVertex& v = mesh.vertices[i];
        dracoMesh.attribute(posAttId)->SetAttributeValue(draco::AttributeValueIndex(i), v.position.data());
        dracoMesh.attribute(normAttId)->SetAttributeValue(draco::AttributeValueIndex(i), v.normal.data());
        dracoMesh.attribute(uvAttId)->SetAttributeValue(draco::AttributeValueIndex(i), v.uv.data());
    }

    for (uint32_t f = 0; f < numFaces; ++f) {
        const uint32_t i0 = mesh.indices[f * 3 + 0];
        const uint32_t i1 = mesh.indices[f * 3 + 1];
        const uint32_t i2 = mesh.indices[f * 3 + 2];
        if (i0 >= numVerts || i1 >= numVerts || i2 >= numVerts) {
            outError = "Mesh index out of bounds during Draco compression.";
            return false;
        }
        draco::Mesh::Face face{
            draco::PointIndex(i0),
            draco::PointIndex(i1),
            draco::PointIndex(i2)
        };
        dracoMesh.SetFace(draco::FaceIndex(f), face);
    }

    draco::Encoder encoder;
    encoder.SetSpeedOptions(std::clamp(speed, 0, 10), std::clamp(speed, 0, 10));
    encoder.SetAttributeQuantization(draco::GeometryAttribute::POSITION, std::clamp(quantPosBits, 8, 24));
    encoder.SetAttributeQuantization(draco::GeometryAttribute::NORMAL, std::clamp(quantNormalBits, 6, 16));
    encoder.SetAttributeQuantization(draco::GeometryAttribute::TEX_COORD, std::clamp(quantUvBits, 6, 16));

    draco::EncoderBuffer buffer;
    const draco::Status status = encoder.EncodeMeshToBuffer(dracoMesh, &buffer);
    if (!status.ok()) {
        outError = std::string("Draco encode failed: ") + status.error_msg();
        return false;
    }

    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(buffer.data());
    outBytes.assign(ptr, ptr + buffer.size());

    outStats.rawBytes = mesh.vertices.size() * sizeof(MeshVertex) + mesh.indices.size() * sizeof(uint32_t);
    outStats.compressedBytes = outBytes.size();
    outStats.vertexCount = numVerts;
    outStats.triangleCount = numFaces;
    return true;
}

bool MeshCompressor::DecompressMesh(
    const uint8_t* bytes,
    size_t size,
    MeshData& outMesh,
    std::string& outError) {
    outMesh = MeshData{};
    if (!bytes || size == 0) {
        outError = "Draco buffer is empty.";
        return false;
    }

    draco::DecoderBuffer buffer;
    buffer.Init(reinterpret_cast<const char*>(bytes), size);

    const auto typeStatus = draco::Decoder::GetEncodedGeometryType(&buffer);
    if (!typeStatus.ok() || typeStatus.value() != draco::TRIANGULAR_MESH) {
        outError = "Draco buffer does not contain a triangular mesh.";
        return false;
    }

    draco::Decoder decoder;
    auto meshStatus = decoder.DecodeMeshFromBuffer(&buffer);
    if (!meshStatus.ok()) {
        outError = std::string("Draco decode failed: ") + meshStatus.status().error_msg();
        return false;
    }

    const std::unique_ptr<draco::Mesh>& dm = meshStatus.value();
    const auto* posAttr = dm->GetNamedAttribute(draco::GeometryAttribute::POSITION);
    if (!posAttr) {
        outError = "Decoded Draco mesh has no POSITION attribute.";
        return false;
    }
    const auto* normAttr = dm->GetNamedAttribute(draco::GeometryAttribute::NORMAL);
    const auto* uvAttr = dm->GetNamedAttribute(draco::GeometryAttribute::TEX_COORD);

    const uint32_t numFaces = dm->num_faces();
    outMesh.vertices.reserve(static_cast<size_t>(numFaces) * 3u);
    outMesh.indices.reserve(static_cast<size_t>(numFaces) * 3u);

    for (draco::FaceIndex f(0); f < numFaces; ++f) {
        const auto& face = dm->face(f);
        for (int corner = 0; corner < 3; ++corner) {
            const draco::PointIndex pi = face[corner];
            MeshVertex v{};
            posAttr->GetValue(posAttr->mapped_index(pi), v.position.data());
            posAttr->ConvertValue<float, 3>(posAttr->mapped_index(pi), v.position.data());
            if (normAttr) {
                normAttr->ConvertValue<float, 3>(normAttr->mapped_index(pi), v.normal.data());
            } else {
                v.normal = {0.0f, 1.0f, 0.0f};
            }
            if (uvAttr) {
                uvAttr->ConvertValue<float, 2>(uvAttr->mapped_index(pi), v.uv.data());
            }
            const uint32_t idx = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.push_back(v);
            outMesh.indices.push_back(idx);
        }
    }

    if (!normAttr) {
        ComputeFlatNormalsIfMissing(outMesh);
    }
    RecomputeBounds(outMesh);
    return true;
}

bool MeshCompressor::SaveDracoFile(
    const MeshData& mesh,
    const std::string& filePath,
    DracoStats& outStats,
    std::string& outError) {
    std::vector<uint8_t> bytes;
    if (!CompressMesh(mesh, bytes, outStats, outError)) {
        return false;
    }
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open Draco output file: " + filePath;
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out.good()) {
        outError = "I/O error writing Draco file: " + filePath;
        return false;
    }
    return true;
}

bool MeshCompressor::LoadDracoFile(
    const std::string& filePath,
    MeshData& outMesh,
    std::string& outError) {
    std::ifstream in(filePath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        outError = "Failed to open Draco file: " + filePath;
        return false;
    }
    const std::streamsize len = in.tellg();
    if (len <= 0) {
        outError = "Draco file is empty: " + filePath;
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(len));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), len)) {
        outError = "Failed to read Draco file: " + filePath;
        return false;
    }
    return DecompressMesh(bytes.data(), bytes.size(), outMesh, outError);
}

} // namespace Pi
