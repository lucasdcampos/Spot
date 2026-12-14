#pragma once

// Engine-internal: Renderer3D's reflection probes, captured into the light they give surfaces, and kept from frame to
// frame in an atlas.

#include "spot/render/fullscreen_pass.h"
#include "spot/render/irradiance_volume_data.h"
#include "spot/render/renderer_3d_internal.h"

#include <array>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Spot::Detail {

// Must match PROBE_LEVELS in surface_lighting.hlsl.
inline constexpr std::uint32_t ProbeLevels = 5;
inline constexpr std::uint32_t ProbeCaptureSize = 128;
inline constexpr std::uint32_t VolumeCaptureSize = 32;

struct VolumeUniforms {
    Vector4 boxMin;
    Vector4 boxMax;
    std::array<std::uint32_t, 4> counts;
};

class ProbeRenderer {
public:
    explicit ProbeRenderer(Renderer3DState& state);

    bool IsValid() const;

    void Select(const std::vector<ReflectionProbeData>& probes);
    std::optional<ReflectionProbeData> GetPendingCapture() const;
    bool IsCaptured(const ReflectionProbeData& probe) const;
    static Camera3D GetFaceCamera(const ReflectionProbeData& probe, std::uint32_t face, const Camera3D& camera);
    std::optional<RenderPassDesc> GetFaceTarget();
    void FinishFace(std::uint32_t face);
    void FinishCapture(const ReflectionProbeData& probe);
    bool Upload();
    std::uint32_t GetCount() const { return m_count; }
    Vector4 GetAtlasUniforms() const;
    // The irradiance volume binds even when lit is false so its own probe captures pick up multi-bounce light.
    void Bind(RenderPass& pass, bool lit) const;

    // Must be called outside any render pass (clears irradiance texture on volume reset).
    void SelectVolume(const std::optional<IrradianceVolumeData>& volume);
    std::vector<std::uint32_t> GetPendingVolumeCaptures(std::uint32_t count) const;
    bool IsVolumeProbeCaptured(std::uint32_t probe) const;
    Vector3 GetVolumeProbePosition(std::uint32_t probe) const;
    float GetVolumeViewDistance() const;
    std::optional<RenderPassDesc> GetVolumeFaceTarget();
    Texture* GetVolumeFaceDepth() const { return m_volumeDistanceDepth.get(); }
    void FinishVolumeFace(std::uint32_t probe, std::uint32_t face, const Camera3D& faceCamera);
    void FinishVolumeCapture(std::uint32_t probe);
    VolumeUniforms GetVolumeUniforms() const;

private:
    struct Entry {
        std::uint64_t id = 0;
        std::uint32_t tile = 0;
        std::uint64_t lastDrawn = 0;
        bool captured = false;
        Vector3 capturedPosition = {};
        std::uint32_t capturedVersion = 0;
    };

    Entry* FindEntry(std::uint64_t id);
    const Entry* FindEntry(std::uint64_t id) const;
    Entry* AddEntry(std::uint64_t id);
    bool CreateCaptureTargets();
    bool CreateIrradiance();
    bool CreateVolumeTargets();
    std::uint32_t GetVolumeProbeCount() const;

    Renderer3DState& m_state;
    std::unique_ptr<FullscreenPass> m_facePass;
    std::unique_ptr<FullscreenPass> m_prefilterPass;
    std::unique_ptr<FullscreenPass> m_irradiancePass;
    std::unique_ptr<FullscreenPass> m_distancePass;
    std::unique_ptr<Texture> m_faceColor;
    std::unique_ptr<Texture> m_faceResolved;
    std::unique_ptr<Texture> m_faceDepth;
    std::unique_ptr<Texture> m_environment;
    std::unique_ptr<Texture> m_atlas;
    std::unique_ptr<Texture> m_irradiance;
    std::unique_ptr<Texture> m_noAtlas;
    std::unique_ptr<Buffer> m_buffer;
    std::unique_ptr<Buffer> m_noProbes;
    std::vector<Entry> m_entries;
    std::vector<ReflectionProbeData> m_probes;
    std::uint32_t m_count = 0;
    bool m_warnedAboutProbes = false;

    std::unique_ptr<Texture> m_volumeFaceColor;
    std::unique_ptr<Texture> m_volumeFaceResolved;
    std::unique_ptr<Texture> m_volumeFaceDepth;
    std::unique_ptr<Texture> m_volumeDistanceDepth;
    std::unique_ptr<Texture> m_volumeEnvironment;
    std::optional<IrradianceVolumeData> m_volume;
    std::vector<std::optional<std::uint32_t>> m_volumeVersions;
    std::vector<std::uint64_t> m_volumeFrames;
};

} // namespace Spot::Detail
