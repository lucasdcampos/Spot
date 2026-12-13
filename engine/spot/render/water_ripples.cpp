#include "spot/render/water_ripples.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace Spot {

namespace {

// Cells from the square's edges over which ripples are damped to nothing, so they do not wrap around to its far side.
constexpr std::int64_t SpongeCells = 12;
// What a cell holds below which it is calm: a tenth of a millimeter, a thousandth of a meter per second, and a
// barely visible share of foam.
constexpr float CalmHeight = 1e-4f;
constexpr float CalmVelocity = 2e-3f;
constexpr float CalmFoam = 0.01f;
// Substeps are no longer than this share of the time a wave takes to cross a cell, which the simulation needs to stay
// steady (it blows up past about 0.7).
constexpr float StableShare = 0.55f;
constexpr int MaxSubsteps = 6;

std::uint16_t ToHalf(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    const std::int32_t exponent = static_cast<std::int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    std::uint32_t mantissa = bits & 0x7FFFFFu;
    if (exponent >= 31) {
        return static_cast<std::uint16_t>(sign | 0x7C00u);
    }
    if (exponent <= 0) {
        if (exponent < -10) {
            return static_cast<std::uint16_t>(sign);
        }
        mantissa |= 0x800000u;
        const std::uint32_t shift = static_cast<std::uint32_t>(14 - exponent);
        const std::uint32_t half = mantissa >> shift;
        // Rounds to nearest.
        return static_cast<std::uint16_t>(sign | (half + ((mantissa >> (shift - 1)) & 1u)));
    }
    const std::uint32_t half = sign | (static_cast<std::uint32_t>(exponent) << 10) | (mantissa >> 13);
    return static_cast<std::uint16_t>(half + ((mantissa >> 12) & 1u));
}

float Smooth01(float value) {
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

WaterRipples::WaterRipples(const WaterRipplesDesc& desc) : m_desc(desc) {
    m_desc.resolution = std::clamp(std::bit_ceil(std::max(m_desc.resolution, 32u)), 32u, 1024u);
    m_desc.cellSize = std::max(m_desc.cellSize, 0.005f);
    m_desc.waveSpeed = std::max(m_desc.waveSpeed, 0.0f);
    m_mask = m_desc.resolution - 1;
    m_tilesAcross = m_desc.resolution / TileCells;
    const std::size_t cells = static_cast<std::size_t>(m_desc.resolution) * m_desc.resolution;
    m_height.assign(cells, 0.0f);
    m_velocity.assign(cells, 0.0f);
    m_foam.assign(cells, 0.0f);
    m_pixels.assign(cells * 4, 0);
    const std::size_t tiles = static_cast<std::size_t>(m_tilesAcross) * m_tilesAcross;
    m_tileActive.assign(tiles, 0);
    m_tileNear.assign(tiles, 0);
    m_tileDirty.assign(tiles, 0);
    m_originX = -static_cast<std::int64_t>(m_desc.resolution / 2);
    m_originZ = m_originX;
}

Vector2 WaterRipples::GetCenter() const {
    const auto half = static_cast<std::int64_t>(m_desc.resolution / 2);
    return {static_cast<float>(m_originX + half) * m_desc.cellSize,
            static_cast<float>(m_originZ + half) * m_desc.cellSize};
}

std::uint32_t WaterRipples::GetIndex(std::int64_t cellX, std::int64_t cellZ) const {
    return (static_cast<std::uint32_t>(cellZ) & m_mask) * m_desc.resolution +
           (static_cast<std::uint32_t>(cellX) & m_mask);
}

bool WaterRipples::Locate(Vector2 position, std::int64_t& cellX, std::int64_t& cellZ, float& fractionX,
                          float& fractionZ) const {
    // Cell centers are half a cell in from the corners, so a point between two centers blends them.
    const float x = position.x / m_desc.cellSize - 0.5f;
    const float z = position.y / m_desc.cellSize - 0.5f;
    const float floorX = std::floor(x);
    const float floorZ = std::floor(z);
    cellX = static_cast<std::int64_t>(floorX);
    cellZ = static_cast<std::int64_t>(floorZ);
    fractionX = x - floorX;
    fractionZ = z - floorZ;
    const auto last = static_cast<std::int64_t>(m_desc.resolution) - 2;
    return cellX >= m_originX && cellX <= m_originX + last && cellZ >= m_originZ && cellZ <= m_originZ + last;
}

void WaterRipples::Recenter(Vector2 center) {
    const auto half = static_cast<std::int64_t>(m_desc.resolution / 2);
    const auto originX = static_cast<std::int64_t>(std::floor(center.x / m_desc.cellSize)) - half;
    const auto originZ = static_cast<std::int64_t>(std::floor(center.y / m_desc.cellSize)) - half;
    if (originX == m_originX && originZ == m_originZ) {
        return;
    }
    const std::int64_t shiftX = originX - m_originX;
    const std::int64_t shiftZ = originZ - m_originZ;
    const auto size = static_cast<std::int64_t>(m_desc.resolution);
    if (std::abs(shiftX) >= size || std::abs(shiftZ) >= size) {
        Clear();
    } else {
        // The cells that come into the square are the ones that went out of its other side, still holding what was
        // there.
        if (shiftX > 0) {
            ClearCells(m_originX + size, originX + size, 0, size);
        } else if (shiftX < 0) {
            ClearCells(originX, m_originX, 0, size);
        }
        if (shiftZ > 0) {
            ClearCells(0, size, m_originZ + size, originZ + size);
        } else if (shiftZ < 0) {
            ClearCells(0, size, originZ, m_originZ);
        }
    }
    m_originX = originX;
    m_originZ = originZ;
}

void WaterRipples::ClearCells(std::int64_t fromX, std::int64_t toX, std::int64_t fromZ, std::int64_t toZ) {
    for (std::int64_t z = fromZ; z < toZ; ++z) {
        for (std::int64_t x = fromX; x < toX; ++x) {
            const std::uint32_t index = GetIndex(x, z);
            m_height[index] = 0.0f;
            m_velocity[index] = 0.0f;
            m_foam[index] = 0.0f;
        }
    }
    // Every tile they are in is packed again, whatever it holds now.
    for (std::int64_t z = fromZ; z < toZ; z += TileCells) {
        for (std::int64_t x = fromX; x < toX; x += TileCells) {
            MarkTile(x, z);
        }
        MarkTile(toX - 1, z);
    }
    for (std::int64_t x = fromX; x < toX; x += TileCells) {
        MarkTile(x, toZ - 1);
    }
    MarkTile(toX - 1, toZ - 1);
}

void WaterRipples::Clear() {
    std::ranges::fill(m_height, 0.0f);
    std::ranges::fill(m_velocity, 0.0f);
    std::ranges::fill(m_foam, 0.0f);
    std::ranges::fill(m_pixels, std::uint16_t{0});
    std::ranges::fill(m_tileActive, std::uint8_t{0});
    std::ranges::fill(m_tileNear, std::uint8_t{0});
    std::ranges::fill(m_tileDirty, std::uint8_t{0});
    m_activeTiles = 0;
    m_pending = false;
    m_changed = true;
}

void WaterRipples::MarkTile(std::int64_t cellX, std::int64_t cellZ) {
    const std::uint32_t tileX = (static_cast<std::uint32_t>(cellX) & m_mask) / TileCells;
    const std::uint32_t tileZ = (static_cast<std::uint32_t>(cellZ) & m_mask) / TileCells;
    m_tileDirty[tileZ * m_tilesAcross + tileX] = 1;
}

void WaterRipples::Disturb(Vector2 position, float radius, float amount) {
    if (!std::isfinite(amount) || !std::isfinite(radius) || !std::isfinite(position.x) || !std::isfinite(position.y) ||
        radius <= 0.0f || amount == 0.0f) {
        return;
    }
    const float cells = std::max(radius / m_desc.cellSize, 1.0f);
    const float extent = cells + 1.0f;
    const float centerX = position.x / m_desc.cellSize - 0.5f;
    const float centerZ = position.y / m_desc.cellSize - 0.5f;
    const auto firstX = static_cast<std::int64_t>(std::floor(centerX - extent));
    const auto lastX = static_cast<std::int64_t>(std::ceil(centerX + extent));
    const auto firstZ = static_cast<std::int64_t>(std::floor(centerZ - extent));
    const auto lastZ = static_cast<std::int64_t>(std::ceil(centerZ + extent));
    const auto size = static_cast<std::int64_t>(m_desc.resolution);
    // A bump narrower than a cell is spread over one, with its volume kept, so a narrower one moves less water.
    const float scale =
        amount * std::min(1.0f, (radius * radius) / (cells * cells * m_desc.cellSize * m_desc.cellSize));
    for (std::int64_t z = std::max(firstZ, m_originZ + 1); z <= std::min(lastZ, m_originZ + size - 2); ++z) {
        for (std::int64_t x = std::max(firstX, m_originX + 1); x <= std::min(lastX, m_originX + size - 2); ++x) {
            const float dx = (static_cast<float>(x) - centerX) / cells;
            const float dz = (static_cast<float>(z) - centerZ) / cells;
            const float distance = dx * dx + dz * dz;
            if (distance >= 1.0f) {
                continue;
            }
            const float falloff = (1.0f - distance) * (1.0f - distance);
            m_height[GetIndex(x, z)] += scale * falloff;
            const std::uint32_t tileX = (static_cast<std::uint32_t>(x) & m_mask) / TileCells;
            const std::uint32_t tileZ = (static_cast<std::uint32_t>(z) & m_mask) / TileCells;
            m_tileActive[tileZ * m_tilesAcross + tileX] = 1;
            m_tileDirty[tileZ * m_tilesAcross + tileX] = 1;
            m_pending = true;
        }
    }
}

void WaterRipples::Wake(Vector2 from, Vector2 to, float radius, float amount) {
    const Vector2 along = to - from;
    const float length = std::sqrt(along.x * along.x + along.y * along.y);
    if (!std::isfinite(length) || radius <= 0.0f) {
        return;
    }
    const float step = std::max(radius * 0.5f, m_desc.cellSize);
    const int count = std::clamp(static_cast<int>(std::ceil(length / step)), 1, 64);
    for (int i = 1; i <= count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count);
        Disturb(from + along * t, radius,
                amount / static_cast<float>(count) * std::max(1.0f, length / (radius * 2.0f)));
    }
}

void WaterRipples::AddFoam(Vector2 position, float radius, float amount) {
    if (!std::isfinite(amount) || !std::isfinite(radius) || radius <= 0.0f || amount <= 0.0f) {
        return;
    }
    const float cells = std::max(radius / m_desc.cellSize, 1.0f);
    const float centerX = position.x / m_desc.cellSize - 0.5f;
    const float centerZ = position.y / m_desc.cellSize - 0.5f;
    const auto size = static_cast<std::int64_t>(m_desc.resolution);
    const auto firstX = static_cast<std::int64_t>(std::floor(centerX - cells));
    const auto lastX = static_cast<std::int64_t>(std::ceil(centerX + cells));
    const auto firstZ = static_cast<std::int64_t>(std::floor(centerZ - cells));
    const auto lastZ = static_cast<std::int64_t>(std::ceil(centerZ + cells));
    for (std::int64_t z = std::max(firstZ, m_originZ + 1); z <= std::min(lastZ, m_originZ + size - 2); ++z) {
        for (std::int64_t x = std::max(firstX, m_originX + 1); x <= std::min(lastX, m_originX + size - 2); ++x) {
            const float dx = (static_cast<float>(x) - centerX) / cells;
            const float dz = (static_cast<float>(z) - centerZ) / cells;
            const float distance = std::sqrt(dx * dx + dz * dz);
            if (distance >= 1.0f) {
                continue;
            }
            float& foam = m_foam[GetIndex(x, z)];
            foam = std::min(foam + amount * Smooth01(1.0f - distance), 1.0f);
            const std::uint32_t tileX = (static_cast<std::uint32_t>(x) & m_mask) / TileCells;
            const std::uint32_t tileZ = (static_cast<std::uint32_t>(z) & m_mask) / TileCells;
            m_tileActive[tileZ * m_tilesAcross + tileX] = 1;
            m_tileDirty[tileZ * m_tilesAcross + tileX] = 1;
            m_pending = true;
        }
    }
}

void WaterRipples::Step(float seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0f) {
        return;
    }
    // The longest step that keeps the waves steady; frames longer than a few of them slow the ripples down, as time
    // that went by in one frame is not worth waves that blow up.
    const float longest = StableShare * m_desc.cellSize / std::max(m_desc.waveSpeed, 1e-3f);
    m_leftover += std::min(seconds, longest * static_cast<float>(MaxSubsteps));
    const int steps = std::clamp(static_cast<int>(std::ceil(m_leftover / longest)), 1, MaxSubsteps);
    const float each = m_leftover / static_cast<float>(steps);
    m_leftover = 0.0f;
    m_pending = false;
    for (int i = 0; i < steps; ++i) {
        StepOnce(each);
    }

    // What each tile that was worked on holds now decides whether it still is, and so its neighbors.
    const std::uint32_t tilesAcross = m_tilesAcross;
    std::uint32_t active = 0;
    for (std::uint32_t tileZ = 0; tileZ < tilesAcross; ++tileZ) {
        for (std::uint32_t tileX = 0; tileX < tilesAcross; ++tileX) {
            const std::uint32_t tile = tileZ * tilesAcross + tileX;
            if (!m_tileActive[tile] && !m_tileNear[tile]) {
                continue;
            }
            bool moving = false;
            for (std::uint32_t z = 0; z < TileCells && !moving; ++z) {
                const std::uint32_t row = (tileZ * TileCells + z) * m_desc.resolution + tileX * TileCells;
                for (std::uint32_t x = 0; x < TileCells; ++x) {
                    const std::uint32_t index = row + x;
                    if (std::abs(m_height[index]) > CalmHeight || std::abs(m_velocity[index]) > CalmVelocity ||
                        m_foam[index] > CalmFoam) {
                        moving = true;
                        break;
                    }
                }
            }
            if (!moving) {
                // Calm: what is left is rounded down to nothing, so the tile and its pixels rest at exactly zero.
                for (std::uint32_t z = 0; z < TileCells; ++z) {
                    const std::uint32_t row = (tileZ * TileCells + z) * m_desc.resolution + tileX * TileCells;
                    for (std::uint32_t x = 0; x < TileCells; ++x) {
                        m_height[row + x] = 0.0f;
                        m_velocity[row + x] = 0.0f;
                        m_foam[row + x] = 0.0f;
                    }
                }
                if (m_tileActive[tile]) {
                    m_tileDirty[tile] = 1;
                }
            } else {
                m_tileDirty[tile] = 1;
            }
            m_tileActive[tile] = moving ? 1 : 0;
            active += moving ? 1 : 0;
        }
    }
    // Waves reach the tiles next to those that move before they move themselves.
    std::ranges::fill(m_tileNear, std::uint8_t{0});
    for (std::uint32_t tileZ = 0; tileZ < tilesAcross; ++tileZ) {
        for (std::uint32_t tileX = 0; tileX < tilesAcross; ++tileX) {
            if (!m_tileActive[tileZ * tilesAcross + tileX]) {
                continue;
            }
            for (std::uint32_t dz = 0; dz < 3; ++dz) {
                for (std::uint32_t dx = 0; dx < 3; ++dx) {
                    const std::uint32_t nearX = (tileX + dx + tilesAcross - 1) % tilesAcross;
                    const std::uint32_t nearZ = (tileZ + dz + tilesAcross - 1) % tilesAcross;
                    m_tileNear[nearZ * tilesAcross + nearX] = 1;
                }
            }
        }
    }
    m_activeTiles = active;
    for (std::uint32_t tileZ = 0; tileZ < tilesAcross; ++tileZ) {
        for (std::uint32_t tileX = 0; tileX < tilesAcross; ++tileX) {
            const std::uint32_t tile = tileZ * tilesAcross + tileX;
            if (m_tileDirty[tile]) {
                Pack(tileX, tileZ);
                m_tileDirty[tile] = 0;
                m_changed = true;
            }
        }
    }
}

void WaterRipples::StepOnce(float seconds) {
    const std::uint32_t resolution = m_desc.resolution;
    const float stiffness = m_desc.waveSpeed * m_desc.waveSpeed * seconds / (m_desc.cellSize * m_desc.cellSize);
    const float keep = std::max(1.0f - m_desc.damping * seconds, 0.0f);
    const float foamKeep = std::exp(-seconds / std::max(m_desc.foamLife, 0.05f));
    const auto size = static_cast<std::int64_t>(resolution);
    const auto spongeOf = [&](std::uint32_t storageX, std::uint32_t storageZ) {
        const std::int64_t relativeX = (static_cast<std::int64_t>(storageX) - m_originX) & m_mask;
        const std::int64_t relativeZ = (static_cast<std::int64_t>(storageZ) - m_originZ) & m_mask;
        const std::int64_t edge =
            std::min(std::min(relativeX, size - 1 - relativeX), std::min(relativeZ, size - 1 - relativeZ));
        return edge >= SpongeCells ? 1.0f : Smooth01(static_cast<float>(edge) / static_cast<float>(SpongeCells));
    };
    // Speeds first, from the heights around, then heights from the new speeds, which keeps the waves steady.
    for (std::uint32_t pass = 0; pass < 2; ++pass) {
        for (std::uint32_t tileZ = 0; tileZ < m_tilesAcross; ++tileZ) {
            for (std::uint32_t tileX = 0; tileX < m_tilesAcross; ++tileX) {
                const std::uint32_t tile = tileZ * m_tilesAcross + tileX;
                if (!m_tileActive[tile] && !m_tileNear[tile]) {
                    continue;
                }
                for (std::uint32_t z = tileZ * TileCells; z < (tileZ + 1) * TileCells; ++z) {
                    const std::uint32_t above = ((z - 1) & m_mask) * resolution;
                    const std::uint32_t row = z * resolution;
                    const std::uint32_t below = ((z + 1) & m_mask) * resolution;
                    for (std::uint32_t x = tileX * TileCells; x < (tileX + 1) * TileCells; ++x) {
                        const std::uint32_t index = row + x;
                        if (pass == 0) {
                            const float laplacian = m_height[row + ((x - 1) & m_mask)] +
                                                    m_height[row + ((x + 1) & m_mask)] + m_height[above + x] +
                                                    m_height[below + x] - 4.0f * m_height[index];
                            m_velocity[index] = (m_velocity[index] + stiffness * laplacian) * keep * spongeOf(x, z);
                        } else {
                            m_height[index] += m_velocity[index] * seconds;
                            m_foam[index] *= foamKeep;
                        }
                    }
                }
            }
        }
    }
}

void WaterRipples::Pack(std::uint32_t tileX, std::uint32_t tileZ) {
    const std::uint32_t resolution = m_desc.resolution;
    const float inverse = 0.5f / m_desc.cellSize;
    for (std::uint32_t z = tileZ * TileCells; z < (tileZ + 1) * TileCells; ++z) {
        const std::uint32_t above = ((z - 1) & m_mask) * resolution;
        const std::uint32_t row = z * resolution;
        const std::uint32_t below = ((z + 1) & m_mask) * resolution;
        for (std::uint32_t x = tileX * TileCells; x < (tileX + 1) * TileCells; ++x) {
            const std::uint32_t index = row + x;
            const float slopeX = (m_height[row + ((x + 1) & m_mask)] - m_height[row + ((x - 1) & m_mask)]) * inverse;
            const float slopeZ = (m_height[below + x] - m_height[above + x]) * inverse;
            std::uint16_t* pixel = &m_pixels[static_cast<std::size_t>(index) * 4];
            pixel[0] = ToHalf(m_height[index]);
            pixel[1] = ToHalf(std::clamp(m_foam[index], 0.0f, 1.0f));
            pixel[2] = ToHalf(slopeX);
            pixel[3] = ToHalf(slopeZ);
        }
    }
}

bool WaterRipples::TakeChanged() {
    const bool changed = m_changed;
    m_changed = false;
    return changed;
}

float WaterRipples::GetHeight(Vector2 position) const {
    std::int64_t x;
    std::int64_t z;
    float fx;
    float fz;
    if (!Locate(position, x, z, fx, fz)) {
        return 0.0f;
    }
    const float top = m_height[GetIndex(x, z)] * (1.0f - fx) + m_height[GetIndex(x + 1, z)] * fx;
    const float bottom = m_height[GetIndex(x, z + 1)] * (1.0f - fx) + m_height[GetIndex(x + 1, z + 1)] * fx;
    return top * (1.0f - fz) + bottom * fz;
}

float WaterRipples::GetFoam(Vector2 position) const {
    std::int64_t x;
    std::int64_t z;
    float fx;
    float fz;
    if (!Locate(position, x, z, fx, fz)) {
        return 0.0f;
    }
    const float top = m_foam[GetIndex(x, z)] * (1.0f - fx) + m_foam[GetIndex(x + 1, z)] * fx;
    const float bottom = m_foam[GetIndex(x, z + 1)] * (1.0f - fx) + m_foam[GetIndex(x + 1, z + 1)] * fx;
    return top * (1.0f - fz) + bottom * fz;
}

Vector2 WaterRipples::GetSlope(Vector2 position) const {
    const float step = m_desc.cellSize;
    const float inverse = 0.5f / step;
    return {(GetHeight({position.x + step, position.y}) - GetHeight({position.x - step, position.y})) * inverse,
            (GetHeight({position.x, position.y + step}) - GetHeight({position.x, position.y - step})) * inverse};
}

} // namespace Spot
