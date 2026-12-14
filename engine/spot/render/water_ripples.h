#pragma once

#include "spot/core/math/vector.h"

#include <cstdint>
#include <vector>

namespace Spot {

struct WaterRipplesDesc {
    // Power of two in [32, 1024].
    std::uint32_t resolution = 256;
    float cellSize = 0.1f;
    float waveSpeed = 1.8f;
    float damping = 1.4f;
    float foamLife = 3.5f;
};

// Toroidally-wrapped 2D wave & foam simulation grid. Packs active tiles into RGBA16F (height, foam, slopeX, slopeZ).
class WaterRipples {
public:
    static constexpr std::uint32_t TileCells = 16;

    explicit WaterRipples(const WaterRipplesDesc& desc = {});

    const WaterRipplesDesc& GetDesc() const { return m_desc; }
    std::uint32_t GetResolution() const { return m_desc.resolution; }
    float GetExtent() const { return static_cast<float>(m_desc.resolution) * m_desc.cellSize; }
    Vector2 GetCenter() const;
    void Recenter(Vector2 center);

    // Negative amount sinks the surface, positive raises it.
    void Disturb(Vector2 position, float radius, float amount);
    void Wake(Vector2 from, Vector2 to, float radius, float amount);
    void AddFoam(Vector2 position, float radius, float amount);

    void Step(float seconds);
    void Clear();

    bool IsActive() const { return m_activeTiles > 0 || m_pending; }
    // Returns true once whenever GetPixels() has changed since the previous call.
    bool TakeChanged();
    const std::vector<std::uint16_t>& GetPixels() const { return m_pixels; }

    float GetHeight(Vector2 position) const;
    float GetFoam(Vector2 position) const;
    Vector2 GetSlope(Vector2 position) const;

private:
    std::uint32_t GetIndex(std::int64_t cellX, std::int64_t cellZ) const;
    bool Locate(Vector2 position, std::int64_t& cellX, std::int64_t& cellZ, float& fractionX, float& fractionZ) const;
    void ClearCells(std::int64_t fromX, std::int64_t toX, std::int64_t fromZ, std::int64_t toZ);
    void StepOnce(float seconds);
    void Pack(std::uint32_t tileX, std::uint32_t tileZ);
    void MarkTile(std::int64_t cellX, std::int64_t cellZ);

    WaterRipplesDesc m_desc;
    std::uint32_t m_mask = 0;
    std::uint32_t m_tilesAcross = 0;
    std::int64_t m_originX = 0;
    std::int64_t m_originZ = 0;
    std::vector<float> m_height;
    std::vector<float> m_velocity;
    std::vector<float> m_foam;
    std::vector<std::uint16_t> m_pixels;
    std::vector<std::uint8_t> m_tileActive;
    std::vector<std::uint8_t> m_tileNear;
    std::vector<std::uint8_t> m_tileDirty;
    std::uint32_t m_activeTiles = 0;
    bool m_changed = false;
    bool m_pending = false;
    float m_leftover = 0.0f;
};

} // namespace Spot
