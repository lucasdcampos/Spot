#pragma once

#include "spot/graphics/texture.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Spot {

class GraphicsDevice;
class RenderContext;
class RenderGraph;

struct RenderGraphTexture {
    static constexpr std::uint32_t Invalid = ~0u;
    std::uint32_t index = Invalid;

    bool IsValid() const { return index != Invalid; }
    bool operator==(const RenderGraphTexture&) const = default;
};

class RenderGraphBuilder {
public:
    RenderGraphTexture Create(std::string_view name, const TextureDesc& desc);
    void Read(RenderGraphTexture texture);
    void Write(RenderGraphTexture texture);
    // Prevents dead-pass culling for side-effect passes (e.g. readbacks).
    void KeepAlways();

private:
    friend class RenderGraph;
    RenderGraphBuilder(RenderGraph& graph, std::uint32_t pass) : m_graph(graph), m_pass(pass) {}

    RenderGraph& m_graph;
    std::uint32_t m_pass;
};

class RenderGraphResources {
public:
    // Returns null for an imported frame target (window).
    Texture* GetTexture(RenderGraphTexture texture) const;
    RenderContext& GetContext() const { return m_context; }

private:
    friend class RenderGraph;
    RenderGraphResources(const RenderGraph& graph, RenderContext& context) : m_graph(graph), m_context(context) {}

    const RenderGraph& m_graph;
    RenderContext& m_context;
};

struct RenderGraphStats {
    std::uint32_t passes = 0;
    std::uint32_t culledPasses = 0;
    std::uint32_t transientTextures = 0;
    std::uint32_t physicalTextures = 0;
    std::uint32_t createdTextures = 0;
};

// Frame pass graph that culls unreferenced passes and aliases transient textures across non-overlapping lifetimes.
// Writing to an imported texture (or calling KeepAlways()) roots a pass; backends handle GPU barriers automatically.
class RenderGraph {
public:
    using Setup = std::function<void(RenderGraphBuilder&)>;
    using Run = std::function<void(RenderGraphResources&)>;

    RenderGraph();
    ~RenderGraph();

    RenderGraph(const RenderGraph&) = delete;
    RenderGraph& operator=(const RenderGraph&) = delete;

    // Pass nullptr for the active frame target.
    RenderGraphTexture Import(std::string_view name, Texture* texture);
    // Runs setup immediately so later passes can reference created textures.
    void AddPass(std::string_view name, const Setup& setup, Run run);
    const TextureDesc& GetDesc(RenderGraphTexture texture) const;

    void Compile();
    bool IsCulled(std::uint32_t pass) const;
    std::uint32_t GetPhysicalIndex(RenderGraphTexture texture) const;

    void Execute(GraphicsDevice& device, RenderContext& context);

    RenderGraphStats GetStats() const { return m_stats; }

private:
    friend class RenderGraphBuilder;
    friend class RenderGraphResources;

    struct Resource {
        std::string name;
        TextureDesc desc;
        bool imported = false;
        Texture* texture = nullptr;
        std::uint32_t firstUse = ~0u;
        std::uint32_t lastUse = 0;
        std::uint32_t physical = ~0u;
    };
    struct Pass {
        std::string name;
        Run run;
        std::vector<std::uint32_t> reads;
        std::vector<std::uint32_t> writes;
        bool keepAlways = false;
        bool culled = false;
    };
    struct Physical {
        TextureDesc desc;
        std::uint32_t lastUse = 0;
        Texture* texture = nullptr;
    };
    struct Kept {
        TextureDesc desc;
        std::unique_ptr<Texture> texture;
        std::uint64_t lastFrame = 0;
        bool taken = false;
    };

    std::vector<Resource> m_resources;
    std::vector<Pass> m_passes;
    std::vector<Physical> m_physical;
    std::vector<Kept> m_kept;
    std::uint64_t m_frame = 0;
    bool m_compiled = false;
    RenderGraphStats m_stats;
};

} // namespace Spot
