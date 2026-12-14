#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>

namespace Spot {

namespace Detail {
struct GraphicsAccess;
} // namespace Detail

enum class TextureFormat {
    Rgba8,
    Bgra8,
    Rgba8Srgb,
    Bgra8Srgb,
    // Depth target only; cannot be uploaded or downloaded.
    Depth32Float,
    Rgba16Float,
    // Not every GPU renders into it; check GraphicsDevice::SupportsRenderTarget().
    R11G11B10Float,
    R8,
    Rg8,
    R16Float,
    Rg16Float,
    R32Float,
    Rg32Float,
    Rgba32Float,
    // Read in HLSL as Texture2D<uint>; cannot be filtered or blended. Check GraphicsDevice::SupportsSampling().
    R32Uint,
    Rgb10A2,
    // 4x4 block-compressed formats (8 or 16 bytes/block): sampled/uploaded/downloaded only, not render targets;
    // mipmaps are uploaded level by level. Check GraphicsCapabilities::compressedTextures.
    Bc1,
    Bc1Srgb,
    Bc3,
    Bc3Srgb,
    Bc4,
    Bc5,
    Bc6hFloat,
    Bc7,
    Bc7Srgb,
};

constexpr bool IsDepthFormat(TextureFormat format) {
    return format == TextureFormat::Depth32Float;
}

constexpr bool IsSrgbFormat(TextureFormat format) {
    return format == TextureFormat::Rgba8Srgb || format == TextureFormat::Bgra8Srgb ||
           format == TextureFormat::Bc1Srgb || format == TextureFormat::Bc3Srgb || format == TextureFormat::Bc7Srgb;
}

constexpr bool IsFloatFormat(TextureFormat format) {
    switch (format) {
    case TextureFormat::Rgba16Float:
    case TextureFormat::R11G11B10Float:
    case TextureFormat::R16Float:
    case TextureFormat::Rg16Float:
    case TextureFormat::R32Float:
    case TextureFormat::Rg32Float:
    case TextureFormat::Rgba32Float:
    case TextureFormat::Bc6hFloat:
        return true;
    default:
        return false;
    }
}

constexpr bool IsCompressedFormat(TextureFormat format) {
    return format >= TextureFormat::Bc1;
}

// Bytes per pixel, or per 4x4 block for compressed formats.
constexpr std::uint32_t GetBytesPerPixel(TextureFormat format) {
    switch (format) {
    case TextureFormat::R8:
        return 1;
    case TextureFormat::Rg8:
    case TextureFormat::R16Float:
        return 2;
    case TextureFormat::Rgba16Float:
    case TextureFormat::Rg32Float:
    case TextureFormat::Bc1:
    case TextureFormat::Bc1Srgb:
    case TextureFormat::Bc4:
        return 8;
    case TextureFormat::Rgba32Float:
    case TextureFormat::Bc3:
    case TextureFormat::Bc3Srgb:
    case TextureFormat::Bc5:
    case TextureFormat::Bc6hFloat:
    case TextureFormat::Bc7:
    case TextureFormat::Bc7Srgb:
        return 16;
    default:
        return 4;
    }
}

constexpr std::uint32_t GetMipSize(std::uint32_t size, std::uint32_t mipLevel) {
    return std::max(size >> mipLevel, 1u);
}

constexpr std::uint32_t GetTextureDataSize(TextureFormat format, std::uint32_t width, std::uint32_t height) {
    if (IsCompressedFormat(format)) {
        return ((width + 3) / 4) * ((height + 3) / 4) * GetBytesPerPixel(format);
    }
    return width * height * GetBytesPerPixel(format);
}

enum class TextureType {
    Texture2D,
    // Six square faces in layers 0..5: +X, -X, +Y, -Y, +Z, -Z (D3D/Vulkan/Metal convention).
    Cube,
    // Sampled only (no render target, storage, MSAA, depth, compressed or mipmaps).
    Texture3D,
};

struct TextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    TextureFormat format = TextureFormat::Rgba8;
    // Cube textures must be square and cannot be depth or multisampled.
    TextureType type = TextureType::Texture2D;
    std::uint32_t depth = 1;
    bool renderTarget = false;
    bool mipmaps = false;
    // >1 for MSAA render targets (cannot be sampled, uploaded or downloaded).
    std::uint32_t sampleCount = 1;
    // Compute write access (2D uncompressed color formats only).
    bool storage = false;
    // Authored mip alpha stores sqrt(normal variance) for roughness filtering; upload level by level.
    bool normalVariance = false;
};

class Texture {
public:
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    std::uint32_t GetWidth() const;
    std::uint32_t GetHeight() const;
    TextureFormat GetFormat() const;
    TextureType GetType() const;
    std::uint32_t GetDepth() const;
    // 6 for Cube, depth for Texture3D, 1 otherwise.
    std::uint32_t GetLayerCount() const;
    bool IsRenderTarget() const;
    bool IsStorage() const;
    bool HasNormalVariance() const;
    std::uint32_t GetMipLevelCount() const;
    std::uint32_t GetSampleCount() const;

    void* GetNativeHandle() const;

    struct Impl;

private:
    friend struct Detail::GraphicsAccess;

    explicit Texture(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
};

enum class CompareOp {
    Never,
    Less,
    LessOrEqual,
    Equal,
    Greater,
    GreaterOrEqual,
    NotEqual,
    Always,
};

enum class TextureFilter {
    Linear,
    Nearest,
};

enum class TextureAddressMode {
    ClampToEdge,
    Repeat,
    MirroredRepeat,
};

struct SamplerDesc {
    TextureFilter filter = TextureFilter::Linear;
    TextureAddressMode addressMode = TextureAddressMode::ClampToEdge;
    float maxAnisotropy = 1.0f;
    // Enables a comparison sampler (SamplerComparisonState in HLSL) when set.
    std::optional<CompareOp> compare = std::nullopt;
};

class Sampler {
public:
    ~Sampler();

    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    void* GetNativeHandle() const;

    struct Impl;

private:
    friend struct Detail::GraphicsAccess;

    explicit Sampler(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
};

} // namespace Spot
