#include "spot/physics/jolt/jolt_shapes.h"

#include "spot/assets/heightmap.h"
#include "spot/core/debug/log.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <algorithm>

namespace Spot::Detail {

namespace {

JPH::RefConst<JPH::Shape> BuildMeshShape(const MeshData& mesh, bool convex) {
    JPH::ShapeSettings::ShapeResult result;
    if (convex) {
        JPH::Array<JPH::Vec3> points;
        points.reserve(mesh.vertices.size());
        for (const MeshVertex& vertex : mesh.vertices) {
            points.push_back(ToJolt(vertex.position));
        }
        result = JPH::ConvexHullShapeSettings(points).Create();
    } else {
        JPH::VertexList vertices;
        vertices.reserve(mesh.vertices.size());
        for (const MeshVertex& vertex : mesh.vertices) {
            vertices.push_back(JPH::Float3(vertex.position.x, vertex.position.y, vertex.position.z));
        }
        JPH::IndexedTriangleList triangles;
        triangles.reserve(mesh.indices.size() / 3);
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            triangles.push_back(JPH::IndexedTriangle(mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]));
        }
        result = JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)).Create();
    }
    if (result.HasError()) {
        Log::GetEngineLogger().Error("Could not build a {} from a mesh of {} vertices: {}",
                                     convex ? "convex hull" : "triangle mesh", mesh.vertices.size(),
                                     result.GetError().c_str());
        return nullptr;
    }
    return result.Get();
}

// Jolt's height fields are square, of a multiple of their blocks along each side: grids of other sides are padded with
// samples that collide with nothing.
JPH::RefConst<JPH::Shape> BuildHeightFieldShape(const Heightmap& heightmap, Vector3 size) {
    constexpr std::uint32_t BlockSize = 4;
    const std::uint32_t side =
        std::max((std::max(heightmap.columns, heightmap.rows) + BlockSize - 1) / BlockSize * BlockSize, 2 * BlockSize);
    std::vector<float> samples(static_cast<std::size_t>(side) * side,
                               JPH::HeightFieldShapeConstants::cNoCollisionValue);
    for (std::uint32_t z = 0; z < heightmap.rows; ++z) {
        for (std::uint32_t x = 0; x < heightmap.columns; ++x) {
            samples[static_cast<std::size_t>(z) * side + x] = heightmap.GetSample(x, z);
        }
    }
    JPH::HeightFieldShapeSettings settings(samples.data(), JPH::Vec3::sZero(),
                                           JPH::Vec3(size.x / static_cast<float>(heightmap.columns - 1), size.y,
                                                     size.z / static_cast<float>(heightmap.rows - 1)),
                                           side);
    settings.mBlockSize = BlockSize;
    // Within a centimeter of the heights drawn.
    settings.mBitsPerSample = settings.CalculateBitsPerSampleForError(0.01f / std::max(size.y, 0.01f));
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) {
        Log::GetEngineLogger().Error("Could not build a height field from a heightmap of {} by {} samples: {}",
                                     heightmap.columns, heightmap.rows, result.GetError().c_str());
        return nullptr;
    }
    return result.Get();
}

} // namespace

JPH::RefConst<JPH::Shape> MeshShapeCache::GetHeightField(const std::shared_ptr<const Heightmap>& heightmap,
                                                         Vector3 size) {
    if (!heightmap || !heightmap->IsValid() || size.x <= 0.0f || size.z <= 0.0f) {
        return nullptr;
    }
    std::erase_if(m_heightFields, [](const HeightField& field) { return field.heightmap.expired(); });
    for (const HeightField& field : m_heightFields) {
        if (field.heightmap.lock() == heightmap && field.size == size) {
            return field.shape;
        }
    }
    JPH::RefConst<JPH::Shape> shape = BuildHeightFieldShape(*heightmap, size);
    if (shape) {
        m_heightFields.push_back({heightmap, size, shape});
    }
    return shape;
}

JPH::RefConst<JPH::Shape> MeshShapeCache::Get(const std::shared_ptr<const MeshData>& mesh, bool convex) {
    if (!mesh) {
        return nullptr;
    }
    // Entries of meshes that are gone go first, so the cache only holds what lives, and so a new mesh at the address
    // of a freed one never gets its shapes.
    std::erase_if(m_shapes, [](const auto& entry) { return entry.second.mesh.expired(); });
    Shapes& shapes = m_shapes[mesh.get()];
    shapes.mesh = mesh;
    JPH::RefConst<JPH::Shape>& shape = convex ? shapes.hull : shapes.triangles;
    if (!shape) {
        shape = BuildMeshShape(*mesh, convex);
    }
    return shape;
}

JPH::RefConst<JPH::Shape> CreateShape(const Shape3D& shape, MeshShapeCache& meshes) {
    const float radius = std::max(shape.radius, MinShapeSize);
    switch (shape.kind) {
    case ShapeKind3D::Mesh:
    case ShapeKind3D::ConvexHull: {
        JPH::RefConst<JPH::Shape> built = meshes.Get(shape.mesh, shape.kind == ShapeKind3D::ConvexHull);
        if (!built) {
            return new JPH::EmptyShape();
        }
        const JPH::Vec3 scale = ToJolt(shape.meshScale);
        if (scale.IsClose(JPH::Vec3::sOne())) {
            return built;
        }
        return new JPH::ScaledShape(built, built->MakeScaleValid(scale));
    }
    case ShapeKind3D::HeightField: {
        JPH::RefConst<JPH::Shape> built = meshes.GetHeightField(shape.heightmap, shape.heightFieldSize);
        return built ? built : JPH::RefConst<JPH::Shape>(new JPH::EmptyShape());
    }
    case ShapeKind3D::Box: {
        const JPH::Vec3 halfExtents = JPH::Vec3::sMax(ToJolt(shape.halfExtents), JPH::Vec3::sReplicate(MinShapeSize));
        // The rounding of the edges cannot exceed the box.
        return new JPH::BoxShape(halfExtents, std::min(JPH::cDefaultConvexRadius, halfExtents.ReduceMin()));
    }
    case ShapeKind3D::Sphere:
        return new JPH::SphereShape(radius);
    case ShapeKind3D::Capsule:
        if (shape.halfHeight <= 0.0f) {
            return new JPH::SphereShape(radius);
        }
        return new JPH::CapsuleShape(shape.halfHeight, radius);
    }
    return new JPH::SphereShape(radius);
}

JPH::RefConst<JPH::Shape> CreateBodyShape(const std::vector<Shape3D>& shapes, MeshShapeCache& meshes) {
    if (shapes.empty()) {
        return new JPH::EmptyShape();
    }
    if (shapes.size() == 1) {
        const Shape3D& shape = shapes.front();
        if (shape.center == Vector3{}) {
            return CreateShape(shape, meshes);
        }
        return new JPH::RotatedTranslatedShape(ToJolt(shape.center), JPH::Quat::sIdentity(),
                                               CreateShape(shape, meshes));
    }

    JPH::StaticCompoundShapeSettings compound;
    for (const Shape3D& shape : shapes) {
        compound.AddShape(ToJolt(shape.center), JPH::Quat::sIdentity(), CreateShape(shape, meshes));
    }
    const JPH::ShapeSettings::ShapeResult result = compound.Create();
    if (result.HasError()) {
        Log::GetEngineLogger().Error("Could not combine the shapes of a body: {}", result.GetError().c_str());
        return new JPH::EmptyShape();
    }
    return result.Get();
}

std::uint32_t GetShapeIndex(const JPH::Shape& shape, const JPH::SubShapeID& subShape) {
    if (shape.GetSubType() == JPH::EShapeSubType::StaticCompound) {
        JPH::SubShapeID remainder;
        return static_cast<const JPH::CompoundShape&>(shape).GetSubShapeIndexFromID(subShape, remainder);
    }
    return 0;
}

} // namespace Spot::Detail
