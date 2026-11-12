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

// The mip levels of the probes' reflections, from a roughness of 0 to 1. Must match PROBE_LEVELS in
// surface_lighting.hlsl.
inline constexpr std::uint32_t ProbeLevels = 5;
// The size of the faces probes capture, and of the first level of their reflections.
inline constexpr std::uint32_t ProbeCaptureSize = 128;
// The size of the faces irradiance volume probes capture, whose light is blurred over the whole sphere anyway.
inline constexpr std::uint32_t VolumeCaptureSize = 32;

// The irradiance volume as the lit shaders take it: its box with the blend distance and the intensity, and its counts
// of probes with their first row of the irradiance, 0 without a volume.
struct VolumeUniforms {
    Vector4 boxMin;
    Vector4 boxMax;
    std::array<std::uint32_t, 4> counts;
};

class ProbeRenderer {
public:
    explicit ProbeRenderer(Renderer3DState& state);

    bool IsValid() const;

    // Keeps the frame's probes, the nearest the camera first, up to Renderer3D::MaxReflectionProbes, each with its
    // tile of the atlas, which keeps the captures of probes drawn in the frames before.
    void Select(const std::vector<ReflectionProbeData>& probes);
    // The probe to capture in this frame, if any: the nearest the camera of those never captured, or else of those
    // that moved or changed version since.
    std::optional<ReflectionProbeData> GetPendingCapture() const;
    // Whether the probe lights the view already, from an earlier capture.
    bool IsCaptured(const ReflectionProbeData& probe) const;
    // A camera at the probe, looking along the face of a cube around it, as the main camera would see.
    static Camera3D GetFaceCamera(const ReflectionProbeData& probe, std::uint32_t face, const Camera3D& camera);
    // The pass a face of a capture draws in, as Renderer3D's pipelines draw: null when it cannot be made.
    std::optional<RenderPassDesc> GetFaceTarget();
    // Copies the face just drawn into its face of the capture.
    void FinishFace(std::uint32_t face);
    // Once the six faces are drawn, blurs the capture into the probe's tile for each roughness and projects its
    // irradiance, so the probe lights the frame from now on.
    void FinishCapture(const ReflectionProbeData& probe);
    // Sends the captured probes of the frame to the GPU, the smallest box first.
    bool Upload();
    // The probes Upload() sent.
    std::uint32_t GetCount() const { return m_count; }
    // The size of a tile's first level, the tiles across the atlas and the inverse of its size, as the lit shaders
    // take them.
    Vector4 GetAtlasUniforms() const;
    // The probes' light where the lit shaders read it, or none, for views that probes do not light. The irradiance
    // volume lights every view, the captures of its own probes included, so its light bounces again each time.
    void Bind(RenderPass& pass, bool lit) const;

    // Keeps the frame's irradiance volume, starting its probes over when it is another one, or its box or counts
    // changed. Draws, so it is called outside any pass.
    void SelectVolume(const std::optional<IrradianceVolumeData>& volume);
    // The volume's probes to capture in this frame, at most the count: those never captured, then those of an older
    // version, then, when it refreshes, those captured longest ago.
    std::vector<std::uint32_t> GetPendingVolumeCaptures(std::uint32_t count) const;
    // Whether the volume's probe was captured, at any version; false past its probes.
    bool IsVolumeProbeCaptured(std::uint32_t probe) const;
    Vector3 GetVolumeProbePosition(std::uint32_t probe) const;
    // How far a volume probe's capture sees: a few cells, past which the sky stands in.
    float GetVolumeViewDistance() const;
    // The pass a face of a volume probe's capture draws in, as Renderer3D's pipelines draw, and the single-sample depth
    // it then draws the face's depth into, for the distances the probe sees; null when they cannot be made.
    std::optional<RenderPassDesc> GetVolumeFaceTarget();
    Texture* GetVolumeFaceDepth() const { return m_volumeDistanceDepth.get(); }
    // Copies the face just drawn into its face of the capture, and keeps the distances it sees.
    void FinishVolumeFace(std::uint32_t probe, std::uint32_t face, const Camera3D& faceCamera);
    // Projects the probe's irradiance once its six faces are drawn, so it lights the frame from now on.
    void FinishVolumeCapture(std::uint32_t probe);
    VolumeUniforms GetVolumeUniforms() const;

private:
    // A probe drawn in a frame, kept while its tile is.
    struct Entry {
        std::uint64_t id = 0;
        std::uint32_t tile = 0;
        std::uint64_t lastDrawn = 0;
        // What it was captured as; an entry not captured yet lights nothing.
        bool captured = false;
        Vector3 capturedPosition = {};
        std::uint32_t capturedVersion = 0;
    };

    Entry* FindEntry(std::uint64_t id);
    const Entry* FindEntry(std::uint64_t id) const;
    // The entry of a probe new to the cache, in a free tile or in place of the probe drawn longest ago; null when
    // every tile is taken by a probe of this frame.
    Entry* AddEntry(std::uint64_t id);
    bool CreateCaptureTargets();
    // The irradiance of the reflection probes and the volume's probes after them, cleared when made.
    bool CreateIrradiance();
    bool CreateVolumeTargets();
    std::uint32_t GetVolumeProbeCount() const;

    Renderer3DState& m_state;
    std::unique_ptr<FullscreenPass> m_facePass;
    std::unique_ptr<FullscreenPass> m_prefilterPass;
    std::unique_ptr<FullscreenPass> m_irradiancePass;
    std::unique_ptr<FullscreenPass> m_distancePass;
    // The faces as drawn, multisampled when Renderer3D's pipelines are, and resolved; the six faces copied into a cube
    // with mipmaps, which the reflections are blurred from.
    std::unique_ptr<Texture> m_faceColor;
    std::unique_ptr<Texture> m_faceResolved;
    std::unique_ptr<Texture> m_faceDepth;
    std::unique_ptr<Texture> m_environment;
    // The probes' reflections, a tile each, and their irradiance, a row each; black ones stand in without probes.
    std::unique_ptr<Texture> m_atlas;
    std::unique_ptr<Texture> m_irradiance;
    std::unique_ptr<Texture> m_noAtlas;
    std::unique_ptr<Buffer> m_buffer;
    std::unique_ptr<Buffer> m_noProbes;
    std::vector<Entry> m_entries;
    // The frame's probes, in Select()'s order.
    std::vector<ReflectionProbeData> m_probes;
    std::uint32_t m_count = 0;
    bool m_warnedAboutProbes = false;

    // The volume's capture, as the reflection probes' but smaller, and the depth of each face.
    std::unique_ptr<Texture> m_volumeFaceColor;
    std::unique_ptr<Texture> m_volumeFaceResolved;
    std::unique_ptr<Texture> m_volumeFaceDepth;
    std::unique_ptr<Texture> m_volumeDistanceDepth;
    std::unique_ptr<Texture> m_volumeEnvironment;
    std::optional<IrradianceVolumeData> m_volume;
    // For each of its probes, the version it was captured at, or none, and the frame it was captured in.
    std::vector<std::optional<std::uint32_t>> m_volumeVersions;
    std::vector<std::uint64_t> m_volumeFrames;
};

} // namespace Spot::Detail
