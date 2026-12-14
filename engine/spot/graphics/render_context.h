#pragma once

#include "spot/core/math/color.h"
#include "spot/graphics/buffer.h"
#include "spot/graphics/compute.h"
#include "spot/graphics/texture.h"
#include "spot/graphics/texture_table.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Spot {

class GraphicsDevice;
class Pipeline;
struct GraphicsCapabilities;
class RenderContext;

struct ColorTarget {
    Texture* texture = nullptr;
    std::uint32_t layer = 0;
    std::uint32_t mipLevel = 0;
    std::optional<Color> clearColor = std::nullopt;
    Texture* resolveTarget = nullptr;
};

struct RenderPassDesc {
    // Null draws into the active frame target (window or offscreen texture).
    Texture* target = nullptr;
    std::uint32_t targetLayer = 0;
    std::uint32_t targetMipLevel = 0;
    std::optional<Color> clearColor = std::nullopt;
    Texture* depthTarget = nullptr;
    std::optional<float> clearDepth = std::nullopt;
    Texture* resolveTarget = nullptr;
    bool resolveToWindow = false;
    // Preserves MSAA samples after resolving so a later pass can draw over them.
    bool keepSamples = false;
    // Depth-only pass (target, clearColor and resolve fields must be unset).
    bool depthOnly = false;
    std::vector<ColorTarget> additionalTargets = {};
};

struct Viewport {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float minDepth = 0.0f;
    float maxDepth = 1.0f;
};

struct ScissorRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

// Only one pass may be open at a time; ends on End() or destruction.
class RenderPass {
public:
    ~RenderPass();

    RenderPass(const RenderPass&) = delete;
    RenderPass& operator=(const RenderPass&) = delete;

    void End();

    void BindPipeline(const Pipeline& pipeline);
    void SetViewport(const Viewport& viewport);
    void SetScissor(const ScissorRect& rect);
    void BindVertexBuffer(std::uint32_t slot, const Buffer& buffer, std::uint32_t offset = 0);
    void BindIndexBuffer(const Buffer& buffer, IndexType type, std::uint32_t offset = 0);
    void BindFragmentTexture(std::uint32_t slot, const Texture& texture, const Sampler& sampler);
    // Storage buffers follow sampled textures in HLSL registers: vertex t{slot} space0, fragment t{samplers + slot} space2.
    void BindVertexStorageBuffer(std::uint32_t slot, const Buffer& buffer);
    void BindFragmentStorageBuffer(std::uint32_t slot, const Buffer& buffer);
    void BindTextureTable(const TextureTable& table);

    // Binds HLSL constant buffer b{slot}; persists across draws and passes within the frame.
    void PushVertexUniformData(std::uint32_t slot, const void* data, std::uint32_t size);
    void PushFragmentUniformData(std::uint32_t slot, const void* data, std::uint32_t size);

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    void PushVertexUniforms(std::uint32_t slot, const T& data) {
        PushVertexUniformData(slot, &data, sizeof(T));
    }

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    void PushFragmentUniforms(std::uint32_t slot, const T& data) {
        PushFragmentUniformData(slot, &data, sizeof(T));
    }

    void Draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1, std::uint32_t firstVertex = 0,
              std::uint32_t firstInstance = 0);
    void DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1, std::uint32_t firstIndex = 0,
                     std::int32_t vertexOffset = 0, std::uint32_t firstInstance = 0);
    void DrawIndirect(const Buffer& buffer, std::uint32_t offset = 0, std::uint32_t drawCount = 1);
    void DrawIndexedIndirect(const Buffer& buffer, std::uint32_t offset = 0, std::uint32_t drawCount = 1);

    void* GetNativeHandle() const;

    struct Impl;

private:
    friend class RenderContext;

    explicit RenderPass(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
    bool m_pipelineBound = false;
};

// Valid only between GraphicsDevice::BeginFrame() and EndFrame().
class RenderContext {
public:
    ~RenderContext();

    RenderContext(const RenderContext&) = delete;
    RenderContext& operator=(const RenderContext&) = delete;

    // Frame target size in pixels (not points).
    int GetWidth() const;
    int GetHeight() const;

    RenderPass BeginRenderPass(const RenderPassDesc& desc = {});
    ComputePass BeginComputePass(const ComputePassDesc& desc = {});
    // Redirects default passes and window resolves to a same-size/format single-sample target; call between passes.
    bool SetFrameTarget(Texture* target);
    // Must be called outside a render pass.
    bool BlitTextureToFrame(const Texture& source);
    // Must be called outside a render pass.
    void GenerateMipmaps(Texture& texture);

    // Nestable GPU timestamp scopes; call between passes.
    void BeginGpuTimer(std::string_view name);
    void EndGpuTimer();

    void* GetNativeHandle() const;

    struct Impl;

private:
    friend class GraphicsDevice;

    RenderContext(Impl& impl, const GraphicsCapabilities& capabilities);

    Impl* m_impl;
    const GraphicsCapabilities* m_capabilities;
};

} // namespace Spot
