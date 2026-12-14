#pragma once

// Engine-internal: which entity layers collide with which, as both physics worlds keep it.

#include "spot/scene/entity.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Spot::Detail {

// Kept symmetric: a layer collides with another exactly when that one collides with it. Every layer collides with
// every layer at first. Layers out of range collide with nothing, and changing them changes nothing.
class LayerMatrix {
public:
    using Masks = std::array<std::uint32_t, Entity::LayerCount>;

    LayerMatrix() { m_masks.fill(~0u); }

    static bool IsLayer(int layer) { return layer >= 0 && layer < Entity::LayerCount; }

    bool Collides(int a, int b) const { return IsLayer(b) && ((GetMask(a) >> b) & 1u) != 0; }
    // A bit per layer the layer collides with.
    std::uint32_t GetMask(int layer) const { return IsLayer(layer) ? m_masks[static_cast<std::size_t>(layer)] : 0u; }
    const Masks& GetMasks() const { return m_masks; }

    // Whether it changed anything, which is false for layers out of range.
    bool Set(int a, int b, bool collides) {
        if (!IsLayer(a) || !IsLayer(b)) {
            return false;
        }
        std::uint32_t mask = GetMask(a);
        mask = collides ? mask | (1u << b) : mask & ~(1u << b);
        return SetMask(a, mask);
    }
    bool SetMask(int layer, std::uint32_t mask) {
        if (!IsLayer(layer)) {
            return false;
        }
        for (int other = 0; other < Entity::LayerCount; ++other) {
            const std::uint32_t bit = 1u << layer;
            std::uint32_t& otherMask = m_masks[static_cast<std::size_t>(other)];
            otherMask = ((mask >> other) & 1u) != 0 ? otherMask | bit : otherMask & ~bit;
        }
        m_masks[static_cast<std::size_t>(layer)] = mask;
        return true;
    }

private:
    Masks m_masks;
};

} // namespace Spot::Detail
