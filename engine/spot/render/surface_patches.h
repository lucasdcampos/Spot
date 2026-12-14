#pragma once

// Engine-internal: what the terrain and the water share. Both draw copies of one small grid of cells over a quadtree
// of patches, finer near the camera, whose vertices slide toward the next level's grid over the last part of each
// level's range, as CDLOD does, so levels meet without cracks and change without popping.

#include "spot/core/math/vector.h"
#include "spot/graphics/pipeline.h"
#include "spot/graphics/texture.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Spot::Detail {

// The share of each level's range over which its vertices slide to the next level's grid.
inline constexpr float PatchMorphShare = 0.3f;
// The range of the coarsest level, which never slides.
inline constexpr float PatchFar = std::numeric_limits<float>::max();

// The levels of a quadtree whose finest patches are that many along X and Z: enough for one patch to cover them.
std::uint32_t GetPatchLevelCount(std::uint32_t patchesX, std::uint32_t patchesZ);

// Whether part of the box between its lowest and highest corners is in front of every plane.
bool IsBoxInView(std::span<const Vector4> planes, Vector3 low, Vector3 high);
// How far the point is from the box, 0 inside it.
float GetDistanceToBox(Vector3 point, Vector3 low, Vector3 high);

// The pipelines a surface made, each kept by what it was made for, as the passes it draws in ask for them.
class SurfacePipelines {
public:
    struct Key {
        // The surface's own variant, such as the kind of pass.
        int variant = 0;
        std::optional<TextureFormat> colorFormat;
        std::uint32_t sampleCount = 1;
        DepthState depth;

        friend bool operator==(const Key&, const Key&) = default;
    };

    // Null when none was made for the key yet.
    const Pipeline* Find(const Key& key) const;
    const Pipeline* Add(const Key& key, std::unique_ptr<Pipeline> pipeline);
    void Clear() { m_pipelines.clear(); }

private:
    std::vector<std::pair<Key, std::unique_ptr<Pipeline>>> m_pipelines;
};

} // namespace Spot::Detail
