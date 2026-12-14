#pragma once

#include "spot/graphics/buffer.h"
#include "spot/graphics/compute.h"
#include "spot/graphics/image.h"
#include "spot/graphics/pipeline.h"
#include "spot/graphics/render_context.h"
#include "spot/graphics/shader.h"
#include "spot/graphics/texture.h"
#include "spot/graphics/texture_table.h"

#include <cstddef>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Spot {

class Window;

enum class GraphicsBackend {
    Auto,
    SdlGpu,
    Vulkan,
};

struct GraphicsConfig {
    // SPOT_GRAPHICS_BACKEND ("sdl_gpu" or "vulkan") overrides Auto.
    GraphicsBackend backend = GraphicsBackend::Auto;
    bool enabled = true;
    bool vsync = true;
    // True encodes linear shader output as sRGB for the window; false presents shader output as-is.
    bool linearWindow = true;
    // Forces all GraphicsCapabilities off to test fallback paths.
    bool baselineOnly = false;
#ifdef NDEBUG
    bool debug = false;
#else
    bool debug = true;
#endif
};

struct GraphicsCapabilities {
    bool compressedTextures = false;
    bool compute = false;
    bool indirectDraws = false;
    std::uint32_t maxIndirectDrawCount = 0;
    std::uint32_t maxColorTargets = 1;
    bool timestamps = false;
    bool bindlessTextures = false;
};

struct GpuTiming {
    std::string name;
    double milliseconds = 0.0;
    std::uint32_t depth = 0;
};

class GraphicsDevice {
public:
    static bool IsSupported();

    static std::unique_ptr<GraphicsDevice> Create(Window& window, const GraphicsConfig& config = {});
    static std::unique_ptr<GraphicsDevice> CreateOffscreen(const GraphicsConfig& config = {});

    ~GraphicsDevice();

    GraphicsDevice(const GraphicsDevice&) = delete;
    GraphicsDevice& operator=(const GraphicsDevice&) = delete;

    std::string_view GetBackendName() const;
    const GraphicsCapabilities& GetCapabilities() const;
    // Latest completed frame's GPU timings (1-2 frames behind); empty without timestamps support.
    const std::vector<GpuTiming>& GetGpuTimings() const;

    // Resources may outlive the device. Creation methods return null on failure after logging.
    std::unique_ptr<Shader> CreateShader(const ShaderDesc& desc);
    std::unique_ptr<Pipeline> CreatePipeline(const PipelineDesc& desc);
    std::unique_ptr<ComputePipeline> CreateComputePipeline(const ComputePipelineDesc& desc);
    std::unique_ptr<Buffer> CreateBuffer(const BufferDesc& desc);

    template <std::ranges::contiguous_range Data>
    std::unique_ptr<Buffer> CreateBuffer(BufferUsage usage, const Data& data) {
        const std::span<const std::byte> bytes = std::as_bytes(std::span(data));
        auto buffer = CreateBuffer({.usage = usage, .size = static_cast<std::uint32_t>(bytes.size())});
        if (buffer) {
            UploadToBuffer(*buffer, bytes);
        }
        return buffer;
    }
    // Ensures buffer holds at least size bytes, replacing it (discarding contents) with a power-of-two capacity when needed.
    bool ReserveBuffer(std::unique_ptr<Buffer>& buffer, BufferUsage usage, std::uint32_t size);

    void UploadToBuffer(Buffer& buffer, std::span<const std::byte> data, std::uint32_t offset = 0,
                        UploadMode mode = UploadMode::Preserve);

    template <std::ranges::contiguous_range Data>
    void UploadToBuffer(Buffer& buffer, const Data& data, std::uint32_t offset = 0,
                        UploadMode mode = UploadMode::Preserve) {
        // Converted to a dynamic extent so the byte overload is chosen instead of this template again.
        UploadToBuffer(buffer, std::span<const std::byte>(std::as_bytes(std::span(data))), offset, mode);
    }

    std::unique_ptr<Texture> CreateTexture(const TextureDesc& desc);
    std::unique_ptr<Texture> CreateTexture(const Image& image, bool mipmaps = false,
                                           TextureFormat format = TextureFormat::Rgba8Srgb);
    std::unique_ptr<Sampler> CreateSampler(const SamplerDesc& desc = {});
    static constexpr std::uint32_t MaxTextureTableCapacity = 1u << 16;
    std::unique_ptr<TextureTable> CreateTextureTable(std::uint32_t capacity);
    // The table keeps the texture alive while bound at index.
    void SetTextureTableEntry(TextureTable& table, std::uint32_t index, const Texture& texture);

    bool SupportsSampleCount(TextureFormat format, std::uint32_t sampleCount) const;
    bool SupportsRenderTarget(TextureFormat format) const;
    bool SupportsSampling(TextureFormat format) const;
    TextureFormat GetWindowFormat() const;

    // Uploads all layers (GetTextureDataSize() bytes each) and regenerates mips for uncompressed textures.
    void UploadToTexture(Texture& texture, std::span<const std::byte> pixels);
    void UploadToTextureLevel(Texture& texture, std::uint32_t mipLevel, std::span<const std::byte> pixels);

    template <std::ranges::contiguous_range Data>
    void UploadToTexture(Texture& texture, const Data& pixels) {
        UploadToTexture(texture, std::span<const std::byte>(std::as_bytes(std::span(pixels))));
    }

    template <std::ranges::contiguous_range Data>
    void UploadToTextureLevel(Texture& texture, std::uint32_t mipLevel, const Data& pixels) {
        UploadToTextureLevel(texture, mipLevel, std::span<const std::byte>(std::as_bytes(std::span(pixels))));
    }

    // Synchronous GPU readback of submitted frames (not the currently recording frame).
    std::vector<std::uint8_t> DownloadTexture(const Texture& texture, std::uint32_t mipLevel = 0);

    bool IsVSyncEnabled() const;
    void SetVSync(bool enabled);

    // Returns null when nothing can be drawn (e.g. minimized). Every non-null Begin*Frame() must pair with EndFrame().
    RenderContext* BeginFrame();
    // target must be a single-sample 2D color render target and stay alive until EndFrame().
    RenderContext* BeginOffscreenFrame(Texture& target);
    void EndFrame();

    void* GetNativeHandle() const;

    struct Impl;

private:
    GraphicsDevice(std::unique_ptr<Impl> impl, bool baselineOnly);

    std::unique_ptr<Impl> m_impl;
    GraphicsCapabilities m_capabilities;
    std::unique_ptr<RenderContext> m_context;
};

} // namespace Spot
