#include "spot/core/math/noise.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Spot {

namespace {

constexpr std::array<std::array<float, 2>, 16> Gradients = {{
    {1.0f, 0.0f},
    {0.9239f, 0.3827f},
    {0.7071f, 0.7071f},
    {0.3827f, 0.9239f},
    {0.0f, 1.0f},
    {-0.3827f, 0.9239f},
    {-0.7071f, 0.7071f},
    {-0.9239f, 0.3827f},
    {-1.0f, 0.0f},
    {-0.9239f, -0.3827f},
    {-0.7071f, -0.7071f},
    {-0.3827f, -0.9239f},
    {0.0f, -1.0f},
    {0.3827f, -0.9239f},
    {0.7071f, -0.7071f},
    {0.9239f, -0.3827f},
}};

float Fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

} // namespace

float GetGradientNoise(float x, float y, std::uint32_t seed) {
    const float floorX = std::floor(x);
    const float floorY = std::floor(y);
    const float fractionX = x - floorX;
    const float fractionY = y - floorY;
    const auto cellX = static_cast<std::int32_t>(floorX);
    const auto cellY = static_cast<std::int32_t>(floorY);
    const auto corner = [&](std::int32_t offsetX, std::int32_t offsetY) {
        std::uint32_t hash = (static_cast<std::uint32_t>(cellX + offsetX) * 73856093u) ^
                             (static_cast<std::uint32_t>(cellY + offsetY) * 19349663u) ^ (seed * 2654435761u);
        hash ^= hash >> 13;
        hash *= 1274126177u;
        hash ^= hash >> 16;
        const auto& gradient = Gradients[hash & 15u];
        return gradient[0] * (fractionX - static_cast<float>(offsetX)) +
               gradient[1] * (fractionY - static_cast<float>(offsetY));
    };
    const float u = Fade(fractionX);
    const float v = Fade(fractionY);
    const float near = corner(0, 0) + (corner(1, 0) - corner(0, 0)) * u;
    const float far = corner(0, 1) + (corner(1, 1) - corner(0, 1)) * u;
    return near + (far - near) * v;
}

float GetFractalNoise(float x, float y, int layers, std::uint32_t seed) {
    float total = 0.0f;
    float amplitude = 1.0f;
    float sum = 0.0f;
    for (int layer = 0; layer < layers; ++layer) {
        total += GetGradientNoise(x, y, seed + static_cast<std::uint32_t>(layer) * 131u) * amplitude;
        sum += amplitude;
        amplitude *= 0.5f;
        const float turnedX = x * 1.62f - y * 1.18f;
        y = x * 1.18f + y * 1.62f;
        x = turnedX + 17.3f;
    }
    return sum > 0.0f ? std::clamp(0.5f + total / sum * 1.25f, 0.0f, 1.0f) : 0.5f;
}

} // namespace Spot
