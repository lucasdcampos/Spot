#include "spot/import/importers/roughness_mips.h"

#include "spot/core/math/vector.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Spot::Detail {

namespace {

template <typename Sample>
Vector4 AverageBox(std::uint32_t width, std::uint32_t height, std::uint32_t outWidth, std::uint32_t outHeight,
                   std::uint32_t x, std::uint32_t y, const Sample& sample) {
    const double left = static_cast<double>(x) * width / outWidth;
    const double right = static_cast<double>(x + 1) * width / outWidth;
    const double top = static_cast<double>(y) * height / outHeight;
    const double bottom = static_cast<double>(y + 1) * height / outHeight;
    Vector4 sum{};
    for (auto sy = static_cast<std::uint32_t>(top); sy < static_cast<std::uint32_t>(std::ceil(bottom)); ++sy) {
        for (auto sx = static_cast<std::uint32_t>(left); sx < static_cast<std::uint32_t>(std::ceil(right)); ++sx) {
            const double weight =
                (std::min(right, static_cast<double>(sx + 1)) - std::max(left, static_cast<double>(sx))) *
                (std::min(bottom, static_cast<double>(sy + 1)) - std::max(top, static_cast<double>(sy)));
            sum = sum + sample(std::min(sx, width - 1), std::min(sy, height - 1)) * static_cast<float>(weight);
        }
    }
    return sum * static_cast<float>(1.0 / ((right - left) * (bottom - top)));
}

std::uint8_t ToByte(float value) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 255.0f)));
}

void StoreMoments(std::uint8_t* pixel, const Vector4& moment) {
    const float length = std::sqrt(moment.x * moment.x + moment.y * moment.y + moment.z * moment.z);
    const float variance = std::max(1.0f - length, 0.0f) / std::max(length, 1e-6f);
    pixel[1] = ToByte(std::sqrt(std::sqrt(std::clamp(moment.w, 0.0f, 1.0f))) * 255.0f);
    pixel[3] = ToByte(std::sqrt(std::min(variance, 1.0f)) * 255.0f);
}

} // namespace

std::optional<TextureFile> GenerateRoughnessMips(const Image& orm, const Image& normals, bool mipmaps) {
    std::uint32_t width = orm.GetWidth();
    std::uint32_t height = orm.GetHeight();
    if (width == 0 || height == 0 || normals.GetWidth() == 0 || normals.GetHeight() == 0) {
        return std::nullopt;
    }
    const auto normalPixels = normals.GetPixels();
    const auto sourcePixels = orm.GetPixels();
    std::vector<Vector4> moments(static_cast<std::size_t>(width) * height);
    std::vector<std::uint8_t> pixels(sourcePixels.begin(), sourcePixels.end());
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t index = static_cast<std::size_t>(y) * width + x;
            auto& moment = moments[index];
            moment = AverageBox(
                normals.GetWidth(), normals.GetHeight(), width, height, x, y, [&](std::uint32_t nx, std::uint32_t ny) {
                    const auto* p = &normalPixels[(static_cast<std::size_t>(ny) * normals.GetWidth() + nx) * 4];
                    const Vector3 n = Normalize(Vector3{p[0] / 127.5f - 1, p[1] / 127.5f - 1, p[2] / 127.5f - 1});
                    return Vector4{n.x, n.y, n.z, 0};
                });
            const float roughness = pixels[index * 4 + 1] / 255.0f;
            const float alpha = roughness * roughness;
            moment.w = alpha * alpha;
            StoreMoments(&pixels[index * 4], moment);
        }
    }
    TextureFile result{.image = Image(1, 1, {0, 0, 0, 0}),
                       .mipmaps = mipmaps,
                       .srgb = false,
                       .compressedFormat = TextureFormat::Rgba8,
                       .width = width,
                       .height = height,
                       .normalVariance = true};
    result.levels.push_back(std::move(pixels));
    while (mipmaps && (width > 1 || height > 1)) {
        const std::uint32_t nextWidth = std::max(width / 2, 1u);
        const std::uint32_t nextHeight = std::max(height / 2, 1u);
        std::vector<Vector4> nextMoments(static_cast<std::size_t>(nextWidth) * nextHeight);
        std::vector<std::uint8_t> nextPixels(static_cast<std::size_t>(nextWidth) * nextHeight * 4);
        const auto& previous = result.levels.back();
        for (std::uint32_t y = 0; y < nextHeight; ++y) {
            for (std::uint32_t x = 0; x < nextWidth; ++x) {
                const std::size_t index = static_cast<std::size_t>(y) * nextWidth + x;
                auto& moment = nextMoments[index];
                moment =
                    AverageBox(width, height, nextWidth, nextHeight, x, y, [&](std::uint32_t sx, std::uint32_t sy) {
                        return moments[static_cast<std::size_t>(sy) * width + sx];
                    });
                const auto color =
                    AverageBox(width, height, nextWidth, nextHeight, x, y, [&](std::uint32_t sx, std::uint32_t sy) {
                        const auto* p = &previous[(static_cast<std::size_t>(sy) * width + sx) * 4];
                        return Vector4{static_cast<float>(p[0]), 0, static_cast<float>(p[2]), 0};
                    });
                auto* out = &nextPixels[index * 4];
                out[0] = ToByte(color.x);
                out[2] = ToByte(color.z);
                StoreMoments(out, moment);
            }
        }
        result.levels.push_back(std::move(nextPixels));
        moments = std::move(nextMoments);
        width = nextWidth;
        height = nextHeight;
    }
    return result;
}

} // namespace Spot::Detail
