#include "spot/graphics/mesh_data.h"

#include <mikktspace.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Spot {

namespace {

// MikkTSpace's view of a mesh: the triangles it is given, by their index in the mesh, and the tangent of each corner
// of the mesh's triangles.
struct TangentMesh {
    const MeshData& mesh;
    std::vector<std::uint32_t> faces;
    std::vector<Vector4> cornerTangents;

    std::size_t GetCorner(int face, int corner) const {
        return static_cast<std::size_t>(faces[static_cast<std::size_t>(face)]) * 3 + static_cast<std::size_t>(corner);
    }

    const MeshVertex& Corner(int face, int corner) const {
        return mesh.vertices[mesh.indices[GetCorner(face, corner)]];
    }
};

TangentMesh& GetTangentMesh(const SMikkTSpaceContext* context) {
    return *static_cast<TangentMesh*>(context->m_pUserData);
}

// A tangent perpendicular to the normal, for surfaces whose texture coordinates give none.
Vector4 MakeAnyTangent(Vector3 normal) {
    const Vector3 axis = std::abs(normal.x) < 0.9f ? Vector3{1.0f, 0.0f, 0.0f} : Vector3{0.0f, 1.0f, 0.0f};
    const Vector3 tangent = Normalize(axis - normal * Dot(axis, normal));
    return {tangent.x, tangent.y, tangent.z, 1.0f};
}

} // namespace

void MeshData::GenerateTangents() {
    if (indices.empty()) {
        return;
    }
    // Triangles with two corners in one place are left out: MikkTSpace would give them their neighbors' tangents
    // after searching every triangle for each of them, which takes minutes for meshes with many of them, such as
    // grass whose blades end in a point. Their corners take the tangents of their vertices instead.
    TangentMesh tangents{*this, {}, std::vector<Vector4>(indices.size())};
    const std::size_t faceCount = indices.size() / 3;
    // One more, for the corners past the last whole triangle that malformed meshes have.
    std::vector<bool> degenerate(faceCount + 1, false);
    for (std::size_t face = 0; face < faceCount; ++face) {
        const Vector3& a = vertices[indices[face * 3]].position;
        const Vector3& b = vertices[indices[face * 3 + 1]].position;
        const Vector3& c = vertices[indices[face * 3 + 2]].position;
        degenerate[face] = a == b || a == c || b == c;
        if (!degenerate[face]) {
            tangents.faces.push_back(static_cast<std::uint32_t>(face));
        }
    }
    SMikkTSpaceInterface callbacks{};
    callbacks.m_getNumFaces = [](const SMikkTSpaceContext* context) {
        return static_cast<int>(GetTangentMesh(context).faces.size());
    };
    callbacks.m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, int) { return 3; };
    callbacks.m_getPosition = [](const SMikkTSpaceContext* context, float out[], int face, int corner) {
        const Vector3 position = GetTangentMesh(context).Corner(face, corner).position;
        out[0] = position.x;
        out[1] = position.y;
        out[2] = position.z;
    };
    callbacks.m_getNormal = [](const SMikkTSpaceContext* context, float out[], int face, int corner) {
        const Vector3 normal = GetTangentMesh(context).Corner(face, corner).normal;
        out[0] = normal.x;
        out[1] = normal.y;
        out[2] = normal.z;
    };
    callbacks.m_getTexCoord = [](const SMikkTSpaceContext* context, float out[], int face, int corner) {
        // Normal maps point +Y toward the texture's top, where v is 0, so the bitangent must point toward lower v.
        const Vector2 uv = GetTangentMesh(context).Corner(face, corner).uv;
        out[0] = uv.x;
        out[1] = -uv.y;
    };
    callbacks.m_setTSpaceBasic = [](const SMikkTSpaceContext* context, const float tangent[], float sign, int face,
                                    int corner) {
        TangentMesh& mesh = GetTangentMesh(context);
        mesh.cornerTangents[mesh.GetCorner(face, corner)] = {tangent[0], tangent[1], tangent[2],
                                                             sign < 0.0f ? -1.0f : 1.0f};
    };
    SMikkTSpaceContext context{&callbacks, &tangents};
    const bool generated = genTangSpaceDefault(&context) != 0;

    // Each corner gives its vertex its tangent; a vertex already given another one is split.
    std::vector<bool> given(vertices.size(), false);
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const std::uint32_t index = indices[i];
        if (degenerate[i / 3]) {
            continue;
        }
        Vector4 tangent = generated ? tangents.cornerTangents[i] : MakeAnyTangent(vertices[index].normal);
        if (LengthSquared(Vector3{tangent.x, tangent.y, tangent.z}) < 1e-12f) {
            tangent = MakeAnyTangent(vertices[index].normal);
        }
        if (!given[index]) {
            vertices[index].tangent = tangent;
            given[index] = true;
            continue;
        }
        const Vector4& existing = vertices[index].tangent;
        const bool same = existing.w == tangent.w && Dot(Vector3{existing.x, existing.y, existing.z},
                                                         Vector3{tangent.x, tangent.y, tangent.z}) > 0.9999f;
        if (!same) {
            MeshVertex split = vertices[index];
            split.tangent = tangent;
            indices[i] = static_cast<std::uint32_t>(vertices.size());
            vertices.push_back(split);
            if (!skin.empty()) {
                skin.push_back(skin[index]);
            }
            given.push_back(true);
        }
    }
    for (std::size_t i = 0; i < indices.size(); ++i) {
        if (const std::uint32_t index = indices[i]; degenerate[i / 3] && !given[index]) {
            vertices[index].tangent = MakeAnyTangent(vertices[index].normal);
            given[index] = true;
        }
    }
}

std::vector<SubMesh> MeshData::GetSubmeshes() const {
    if (!submeshes.empty()) {
        return submeshes;
    }
    return {{0, static_cast<std::uint32_t>(indices.size())}};
}

void MeshData::AppendSubmesh(const MeshData& mesh) {
    if (submeshes.empty() && !indices.empty()) {
        submeshes.push_back({0, static_cast<std::uint32_t>(indices.size())});
    }
    const auto firstVertex = static_cast<std::uint32_t>(vertices.size());
    submeshes.push_back({static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(mesh.indices.size())});
    if (!skin.empty() || !mesh.skin.empty()) {
        skin.resize(vertices.size());
        if (mesh.skin.empty()) {
            skin.resize(vertices.size() + mesh.vertices.size());
        } else {
            skin.insert(skin.end(), mesh.skin.begin(), mesh.skin.end());
        }
    }
    vertices.insert(vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
    for (const std::uint32_t index : mesh.indices) {
        indices.push_back(firstVertex + index);
    }
}

void MeshData::RecalculateNormals() {
    for (auto& vertex : vertices) {
        vertex.normal = {};
    }
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        auto& a = vertices[indices[i]];
        auto& b = vertices[indices[i + 1]];
        auto& c = vertices[indices[i + 2]];
        // Not normalized: its length is twice the triangle's area, which weights larger faces more.
        const Vector3 faceNormal = Cross(b.position - a.position, c.position - a.position);
        a.normal += faceNormal;
        b.normal += faceNormal;
        c.normal += faceNormal;
    }
    for (auto& vertex : vertices) {
        vertex.normal = Normalize(vertex.normal);
    }
}

BoundingBox MeshData::GetBoundingBox() const {
    if (vertices.empty()) {
        return {};
    }
    BoundingBox box{vertices.front().position, vertices.front().position};
    for (const auto& vertex : vertices) {
        box.min = {std::min(box.min.x, vertex.position.x), std::min(box.min.y, vertex.position.y),
                   std::min(box.min.z, vertex.position.z)};
        box.max = {std::max(box.max.x, vertex.position.x), std::max(box.max.y, vertex.position.y),
                   std::max(box.max.z, vertex.position.z)};
    }
    return box;
}

BoundingSphere MeshData::GetBounds() const {
    if (vertices.empty()) {
        return {};
    }
    BoundingSphere bounds{.center = GetBoundingBox().GetCenter()};
    for (const auto& vertex : vertices) {
        bounds.radius = std::max(bounds.radius, Distance(bounds.center, vertex.position));
    }
    return bounds;
}

} // namespace Spot
