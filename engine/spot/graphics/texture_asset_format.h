#pragma once

#include "spot/assets/asset_file.h"
#include "spot/graphics/image.h"
#include "spot/graphics/texture.h"

namespace Spot::Detail {

struct TextureFile {
    // The pixels; a placeholder when the texture is block-compressed.
    Image image;
    bool mipmaps = true;
    // Colors, read as linear light, or data read as it is.
    bool srgb = true;
    // A precomputed mip chain: BC1/BC3 or authored RGBA8 levels. The first is width by height, each following level
    // half the size down to 1x1. The legacy field name also covers uncompressed chains.
    std::optional<TextureFormat> compressedFormat = std::nullopt;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::vector<std::uint8_t>> levels = {};
    // Valid for precomputed levels: alpha encodes sqrt(normal variance).
    bool normalVariance = false;
};

void Encode(BinaryWriter& writer, const TextureFile& texture);
std::optional<TextureFile> DecodeTexture(std::span<const std::byte> data);
// RGBA pixels from a level of BC1 or BC3 blocks, for GPUs that cannot sample them.
std::vector<std::uint8_t> DecompressBlocks(TextureFormat format, std::uint32_t width, std::uint32_t height,
                                           std::span<const std::uint8_t> blocks);

} // namespace Spot::Detail
