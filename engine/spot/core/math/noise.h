#pragma once

#include <cstdint>

namespace Spot {

// Gradient noise over the plane: smooth, with no favored direction and features about a unit wide, from about -0.7 to
// 0.7. The same point and seed give the same value on every platform.
float GetGradientNoise(float x, float y, std::uint32_t seed = 0);

// Layers of gradient noise from broad to fine, each twice as fine and half as strong as the last and turned from it, so
// nothing lines up with the axes: from 0 to 1, mostly around 0.5.
float GetFractalNoise(float x, float y, int layers, std::uint32_t seed = 0);

} // namespace Spot
