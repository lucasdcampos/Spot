#pragma once

#include <cstdint>

namespace Spot {

// Gradient noise over the plane: smooth, with no favored direction and features about a unit wide, from about -0.7 to
// 0.7. The same point and seed give the same value on every platform.
float GetGradientNoise(float x, float y, std::uint32_t seed = 0);

// Layers of gradient noise from broad to fine, each twice as fine and half as strong as the last and turned from it, so
// nothing lines up with the axes: from 0 to 1, mostly around 0.5.
float GetFractalNoise(float x, float y, int layers, std::uint32_t seed = 0);

// The value of fractal noise of that many layers under which the share of the plane lies, so that where it is above it
// covers 1 - share of the ground: thresholding by it covers as much as asked, though the noise is mostly around 0.5.
float GetFractalNoiseQuantile(int layers, float share);

// How much of a patch covering coverage of the ground, from 0 to 1, is there by the noise's value, with soft edges
// as wide as softness of the noise's range around the threshold: 0 or 1 inside or outside, between them at its edge.
float GetNoiseCover(float noise, int layers, float coverage, float softness = 0.04f);

} // namespace Spot
