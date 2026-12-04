#pragma once

// Engine-internal: how Renderer3D batches the meshes of a frame and draws them, into the view and the camera's depth.

#include "spot/graphics/shader.h"
#include "spot/render/renderer_3d_internal.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Spot::Detail {

// What of the commands in view MeshBatcher::Flush() draws: opaque and cutout ones, or transparent ones, which blend
// over what was drawn before them, the sky's clouds included.
enum class MeshLayer {
    Opaque,
    Transparent,
};

class MeshBatcher {
public:
    explicit MeshBatcher(Renderer3DState& state);

    bool IsValid() const;

    // Queues the level of detail of the object, drawn with the material.
    void AddCommand(const RenderMeshObject& object, const Material& material, std::uint32_t level = 0);
    // Leaves what the camera cannot see out of the view's pass, gives the commands their looks and sorts them, so
    // those that look the same are drawn as instances of one draw.
    void Prepare();
    // Sends every command's transforms, and the skinned meshes' joints, to their buffers, in the commands' order.
    bool UploadInstances();
    // Draws the depth of the opaque and cutout commands in view into the view's depth target, with the vertex shaders
    // of the view's pass, so that pass can test for the very same depth. Returns whether it drew, having then cleared
    // the depth as the view's target asks; it does not without Renderer3DConfig::depthPrepass or a depth target.
    bool DrawDepthPrepass(RenderContext& context);
    // Draws the commands in view of the layer into the pass, which has the frame's lighting bound. After
    // DrawDepthPrepass(), opaque and cutout ones are only tested against its depth, which already holds them.
    void Flush(RenderPass& pass, bool depthPrepassed, MeshLayer layer);
    // Draws what the view's pass drew, but transparent surfaces, into readable single-sample depth. Repeated meshes
    // share instanced draws; GPU worlds reuse their compact visible lists when available.
    // Into the target when given, which must be the view's size, rather than its own texture.
    const Texture* RenderCameraDepth(RenderContext& context, Texture* into = nullptr);
    // The same as RenderCameraDepth(), from the depth DrawDepthPrepass() left in the view's single-sample target:
    // copies it, then draws only the custom surfaces over it, rather than every mesh again. Null when the target
    // cannot be read so.
    const Texture* RenderCameraDepthFromPrepass(RenderContext& context, const Texture& prepassDepth);
    // What RenderCameraDepth() drew last.
    const Texture* GetCameraDepth() const { return m_cameraDepth.get(); }

private:
    // Gives the commands their looks.
    void AssignLooks();
    const Pipeline* GetPipeline(const DrawCommand& command, bool depthPrepassed);

    Renderer3DState& m_state;
    std::unique_ptr<Pipeline> m_pipeline;
    std::unique_ptr<Pipeline> m_doubleSidedPipeline;
    std::unique_ptr<Pipeline> m_transparentPipeline;
    std::unique_ptr<Pipeline> m_doubleSidedTransparentPipeline;
    // Single-sided ones for mirroring transforms, which cull front faces, as the mirror winds them clockwise.
    std::unique_ptr<Pipeline> m_mirroredPipeline;
    std::unique_ptr<Pipeline> m_mirroredTransparentPipeline;
    // Transparent surfaces lying on others, pulled toward the viewer, by cull mode; see Material::decal.
    std::unique_ptr<Pipeline> m_decalPipeline;
    std::unique_ptr<Pipeline> m_doubleSidedDecalPipeline;
    std::unique_ptr<Pipeline> m_mirroredDecalPipeline;
    std::array<std::unique_ptr<Pipeline>, 6> m_skinnedPipelines;
    // Coated materials use a separate fragment variant so ordinary surfaces do not pay its register pressure.
    // Create only the cull/skin/transparency/prepass combinations that the scene actually uses.
    std::unique_ptr<Shader> m_coatedFragment;
    std::array<std::unique_ptr<Shader>, 2> m_coatedVertices;
    std::array<std::unique_ptr<Pipeline>, 18> m_coatedPipelines;
    // The depth prepass's, by cull mode (back, front for mirroring transforms, none for double-sided), then cutout,
    // then skinned; and the view's pass's for what the prepass drew, tested against it without writing, by cull mode
    // then skinned. Made with Renderer3DConfig::depthPrepass.
    std::array<std::unique_ptr<Pipeline>, 12> m_prepassPipelines;
    std::array<std::unique_ptr<Pipeline>, 6> m_prepassedPipelines;
    std::unique_ptr<Buffer> m_prepassIndices;
    std::vector<std::uint32_t> m_prepassOrder;
    // Bound in place of the instances a culling pass kept, for draws without one.
    std::unique_ptr<Buffer> m_noVisible;

    std::array<std::unique_ptr<Pipeline>, 12> m_cameraDepthPipelines;
    std::unique_ptr<Pipeline> m_depthCopyPipeline;
    std::vector<InstanceData> m_instanceData;
    std::unique_ptr<Texture> m_cameraDepth;
    std::unique_ptr<Buffer> m_cameraDepthIndices;
    std::vector<std::uint32_t> m_cameraDepthOrder;

    // What Prepare() sorts the commands by, small enough to move around cheaply, and where they go once sorted.
    struct SortEntry {
        bool transparent;
        bool hidden;
        bool doubleSided;
        bool mirrored;
        AlphaMode alphaMode;
        std::uint32_t look;
        const Mesh* mesh;
        std::uint32_t firstIndex;
        // Along the camera's forward axis for surfaces that hide what is behind; the squared distance from the eye
        // for transparent ones.
        float depth;
        std::uint32_t index;
    };
    std::vector<SortEntry> m_sortEntries;
    std::vector<DrawCommand> m_sortedCommands;
};

} // namespace Spot::Detail
