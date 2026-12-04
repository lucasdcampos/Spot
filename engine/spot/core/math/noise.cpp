#include "spot/core/math/noise.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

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

float GetFractalNoiseQuantile(int layers, float share) {
    constexpr int MaxLayers = 8;
    constexpr int Samples = 16384;
    // The noise's values over a wide stretch of the plane, sorted once per number of layers.
    static const std::array<std::vector<float>, MaxLayers + 1> sorted = [] {
        std::array<std::vector<float>, MaxLayers + 1> tables;
        for (int count = 1; count <= MaxLayers; ++count) {
            std::vector<float>& values = tables[static_cast<std::size_t>(count)];
            values.reserve(Samples);
            for (int i = 0; i < Samples; ++i) {
                // Points on a coarse lattice, turned, far enough apart that their values are as good as independent.
                const float x = static_cast<float>(i % 128) * 3.17f + static_cast<float>(i / 128) * 0.71f;
                const float y = static_cast<float>(i / 128) * 3.29f - static_cast<float>(i % 128) * 0.53f;
                values.push_back(GetFractalNoise(x, y, count, 977u));
            }
            std::ranges::sort(values);
        }
        return tables;
    }();
    const std::vector<float>& values = sorted[static_cast<std::size_t>(std::clamp(layers, 1, MaxLayers))];
    const float at = std::clamp(share, 0.0f, 1.0f) * static_cast<float>(values.size() - 1);
    const auto below = static_cast<std::size_t>(at);
    const std::size_t above = std::min(below + 1, values.size() - 1);
    return values[below] + (values[above] - values[below]) * (at - static_cast<float>(below));
}

float GetNoiseCover(float noise, int layers, float coverage, float softness) {
    if (coverage <= 0.0f) {
        return 0.0f;
    }
    if (coverage >= 1.0f) {
        return 1.0f;
    }
    const float threshold = GetFractalNoiseQuantile(layers, 1.0f - coverage);
    const float t = std::clamp((noise - threshold + softness) / std::max(softness * 2.0f, 1e-5f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace Spot
