#pragma once

#include "spot/graphics/texture.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Spot {

namespace Detail {
struct GraphicsAccess;
} // namespace Detail

class Shader;

enum class PrimitiveType {
    TriangleList,
    TriangleStrip,
    LineList,
    LineStrip,
    PointList,
};

enum class BlendMode {
    None,
    Alpha,
    Additive,
    Premultiplied,
};

enum class CullMode {
    None,
    Front,
    Back,
};

struct DepthState {
    TextureFormat format = TextureFormat::Depth32Float;
    bool test = true;
    bool write = true;
    CompareOp compare = CompareOp::Less;
    float biasConstant = 0.0f;
    float biasSlope = 0.0f;
    bool clamp = false;

    friend bool operator==(const DepthState&, const DepthState&) = default;
};

enum class VertexFormat {
    Float,
    Float2,
    Float3,
    Float4,
    UInt4,
    UByte4Normalized,
};

std::uint32_t GetVertexFormatSize(VertexFormat format);

// Location N maps to the N-th vertex shader input field; D3D12 requires semantic TEXCOORD{N}.
struct VertexAttribute {
    std::uint32_t location = 0;
    VertexFormat format = VertexFormat::Float;
    std::uint32_t offset = 0;
};

enum class VertexInputRate {
    Vertex,
    Instance,
};

struct VertexBufferLayout {
    std::uint32_t stride = 0;
    std::vector<VertexAttribute> attributes = {};
    VertexInputRate inputRate = VertexInputRate::Vertex;
};

struct PipelineDesc {
    const Shader* vertexShader = nullptr;
    const Shader* fragmentShader = nullptr;
    std::vector<VertexBufferLayout> vertexBuffers = {};
    PrimitiveType primitiveType = PrimitiveType::TriangleList;
    BlendMode blendMode = BlendMode::None;
    // Front faces wind counterclockwise.
    CullMode cullMode = CullMode::None;
    // Window swapchain format when unset.
    std::optional<TextureFormat> targetFormat = std::nullopt;
    // For RenderPassDesc::depthOnly passes; ignores targetFormat and blendMode.
    bool depthOnly = false;
    // Must match whether the render pass has a depth target.
    std::optional<DepthState> depth = std::nullopt;
    std::uint32_t sampleCount = 1;
    std::vector<TextureFormat> additionalTargetFormats = {};
    bool textureTable = false;
};

class Pipeline {
public:
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    void* GetNativeHandle() const;

    struct Impl;

private:
    friend struct Detail::GraphicsAccess;

    explicit Pipeline(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
};

} // namespace Spot
