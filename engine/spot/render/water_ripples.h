#pragma once

#include "spot/core/math/vector.h"

#include <cstdint>
#include <vector>

namespace Spot {

struct WaterRipplesDesc {
    // Cells along each side of the square the ripples are kept in; a power of two from 32 to 1024.
    std::uint32_t resolution = 256;
    // Meters across one cell, which is the smallest ripple it can show: about three cells make one.
    float cellSize = 0.1f;
    // Meters per second the ripples spread at.
    float waveSpeed = 1.8f;
    // The share of their height and speed that ripples lose each second.
    float damping = 1.4f;
    // Seconds that foam takes to lose most of its white.
    float foamLife = 3.5f;
};

// The ripples on a patch of water that things stir, kept as a simulation on a square grid that follows a point, so
// waves that things make are rings that spread, bounce off one another and fade, rather than effects drawn at one
// place and moment: feet that wade, shots that go in, the wash of rotors, a boat's wake. Each cell holds a height and a
// speed, which the wave equation moves, and how much foam is on it, which fades.
//
// The grid is kept in the world's cells, wrapped over its memory, so following a point only clears the cells that
// come into it. Only the parts that have something in them are worked on (tiles of cells that are, or are next to,
// ones that move), so a calm patch costs nothing, and the state is packed as the half floats of the texture water
// draws with, only while it changes: red is the height in meters, green the foam from 0 to 1, and blue and alpha the
// slope along X and Z, for the shader to tilt the normals by.
class WaterRipples {
public:
    // The cells along a tile that is worked on or left alone as a whole.
    static constexpr std::uint32_t TileCells = 16;

    explicit WaterRipples(const WaterRipplesDesc& desc = {});

    const WaterRipplesDesc& GetDesc() const { return m_desc; }
    std::uint32_t GetResolution() const { return m_desc.resolution; }
    // Meters across the whole square.
    float GetExtent() const { return static_cast<float>(m_desc.resolution) * m_desc.cellSize; }
    // The middle of the square along X and Z, as the whole cell it is on puts it.
    Vector2 GetCenter() const;
    // Moves the square to be centered on the point, to the cell: ripples stay where they are in the world, and those
    // that fall out of the square are lost.
    void Recenter(Vector2 center);

    // Pushes the surface by amount meters at the point, most at its middle and none at radius meters: negative sinks
    // it, as a foot or a shot does, positive raises it. Outside the square, it does nothing.
    void Disturb(Vector2 position, float radius, float amount);
    // Does that along the way from one point to another, as a body wading or a boat moving does, every fraction of
    // its radius.
    void Wake(Vector2 from, Vector2 to, float radius, float amount);
    // Whitens the surface at the point, from 0 to 1.
    void AddFoam(Vector2 position, float radius, float amount);

    // Moves time on by seconds, in steps small enough to keep the waves steady.
    void Step(float seconds);
    // Calms and clears everything.
    void Clear();

    // Whether anything in it moves or shows.
    bool IsActive() const { return m_activeTiles > 0 || m_pending; }
    // Whether the pixels differ from what GetPixels() last gave, once, so they are sent to the GPU only then.
    bool TakeChanged();
    // The state as the texture holds it, the cells' own order (which is the world's, wrapped), four half floats each.
    const std::vector<std::uint16_t>& GetPixels() const { return m_pixels; }

    // What the square holds at a point of the world, where it is inside it, else 0.
    float GetHeight(Vector2 position) const;
    float GetFoam(Vector2 position) const;
    Vector2 GetSlope(Vector2 position) const;

private:
    std::uint32_t GetIndex(std::int64_t cellX, std::int64_t cellZ) const;
    // The cell at the point and the fractions of the way to the next, or false outside the square.
    bool Locate(Vector2 position, std::int64_t& cellX, std::int64_t& cellZ, float& fractionX, float& fractionZ) const;
    void ClearCells(std::int64_t fromX, std::int64_t toX, std::int64_t fromZ, std::int64_t toZ);
    void StepOnce(float seconds);
    void Pack(std::uint32_t tileX, std::uint32_t tileZ);
    void MarkTile(std::int64_t cellX, std::int64_t cellZ);

    WaterRipplesDesc m_desc;
    std::uint32_t m_mask = 0;
    std::uint32_t m_tilesAcross = 0;
    // The cell at the square's corner of lowest X and Z, in the world's cells.
    std::int64_t m_originX = 0;
    std::int64_t m_originZ = 0;
    std::vector<float> m_height;
    std::vector<float> m_velocity;
    std::vector<float> m_foam;
    std::vector<std::uint16_t> m_pixels;
    // Per tile, in the square's order: whether it moves or shows anything, whether it is next to a tile that does, and
    // whether what it holds changed since it was packed.
    std::vector<std::uint8_t> m_tileActive;
    std::vector<std::uint8_t> m_tileNear;
    std::vector<std::uint8_t> m_tileDirty;
    std::uint32_t m_activeTiles = 0;
    bool m_changed = false;
    // Whether something was added since the last step, which the tiles it is in take into account then.
    bool m_pending = false;
    float m_leftover = 0.0f;
};

} // namespace Spot
