#include "spot/render/temporal_antialiasing.h"

#include "spot/core/debug/log.h"
#include "spot/core/debug/profiler.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/render_context.h"

#include "temporal_antialiasing.frag.h"
#include "temporal_sharpen.frag.h"

#include <algorithm>
#include <cmath>

namespace Spot {

namespace {

constexpr TextureFormat HistoryFormat = TextureFormat::Rgba16Float;

// These mirror the shaders' uniforms.
struct ResolveUniforms {
    Matrix4 reprojection;
    Matrix4 toPreviousView;
    Matrix4 inverseProjection;
    Vector4 viewSize;
    Vector4 params;
};

float Halton(std::uint32_t index, std::uint32_t base) {
    float result = 0.0f;
    float fraction = 1.0f;
    while (index > 0) {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}

// Of the camera's rotation and projection, with positions relative to the camera, which keeps world coordinates far
// from the origin out of the matrices' precision.
Matrix4 GetRelativeViewProjection(const Matrix4& projection, const Camera3D& camera) {
    return projection * Matrix4::Rotation(Inverse(camera.rotation));
}

} // namespace

std::unique_ptr<TemporalAntialiasing> TemporalAntialiasing::Create(GraphicsDevice& device) {
    auto taa = std::unique_ptr<TemporalAntialiasing>(new TemporalAntialiasing());
    taa->m_device = &device;
    taa->m_resolvePass =
        FullscreenPass::Create(device, Detail::Shaders::TemporalAntialiasingFrag, {.targetFormat = HistoryFormat});
    taa->m_sharpenPass =
        FullscreenPass::Create(device, Detail::Shaders::TemporalSharpenFrag, {.targetFormat = HistoryFormat});
    taa->m_pointSampler = device.CreateSampler({.filter = TextureFilter::Nearest});
    taa->m_linearSampler = device.CreateSampler();
    if (!taa->m_resolvePass || !taa->m_sharpenPass || !taa->m_pointSampler || !taa->m_linearSampler) {
        Log::GetEngineLogger().Error("Could not create temporal antialiasing");
        return nullptr;
    }
    return taa;
}

Vector2 TemporalAntialiasing::GetJitter(std::uint32_t frame) {
    // Eight samples cover the pixel evenly and repeat often enough that history converges on all of them.
    const std::uint32_t index = frame % 8 + 1;
    return {Halton(index, 2) - 0.5f, Halton(index, 3) - 0.5f};
}

Camera3D TemporalAntialiasing::BeginFrame(const Camera3D& camera, Vector2 viewSize, const void* identity) {
    if (!m_previous || m_identity != identity || m_viewSize != viewSize ||
        m_previous->orthographic != camera.orthographic ||
        std::abs(m_previous->fieldOfView - camera.fieldOfView) > 1e-3f ||
        std::abs(m_previous->orthographicSize - camera.orthographicSize) > 1e-3f ||
        m_previous->projectionOverride.has_value() != camera.projectionOverride.has_value()) {
        Reset();
    }
    m_identity = identity;
    m_viewSize = viewSize;
    m_camera = camera;
    m_camera.jitter = GetJitter(m_frame);
    return m_camera;
}

std::optional<PreviousFrameData> TemporalAntialiasing::GetPreviousFrame() const {
    if (m_reset || !m_previous || !m_history[1 - m_next]) {
        return std::nullopt;
    }
    return PreviousFrameData{.image = m_history[1 - m_next].get(), .camera = *m_previous};
}

const Texture* TemporalAntialiasing::Render(RenderContext& context, const Texture& hdr, const Texture& depth,
                                            const TemporalAntialiasingSettings& settings) {
    const std::uint32_t width = hdr.GetWidth();
    const std::uint32_t height = hdr.GetHeight();
    if (width == 0 || height == 0 || depth.GetWidth() != width || depth.GetHeight() != height ||
        hdr.GetFormat() != HistoryFormat) {
        return nullptr;
    }
    if (!m_history[0] || m_history[0]->GetWidth() != width || m_history[0]->GetHeight() != height) {
        const TextureDesc desc{.width = width, .height = height, .format = HistoryFormat, .renderTarget = true};
        m_history[0] = m_device->CreateTexture(desc);
        m_history[1] = m_device->CreateTexture(desc);
        m_sharpened = m_device->CreateTexture(desc);
        m_reset = true;
        if (!m_history[0] || !m_history[1] || !m_sharpened) {
            m_history[0].reset();
            return nullptr;
        }
    }
    SPOT_PROFILE_SCOPE("TemporalAntialiasing::Render");
    const Vector2 size{static_cast<float>(width), static_cast<float>(height)};
    const Camera3D& previous = m_previous && !m_reset ? *m_previous : m_camera;
    const Matrix4 projection = m_camera.GetProjection(size);
    const Matrix4 inverseCurrent = Inverse(GetRelativeViewProjection(projection, m_camera));
    // From the current camera's position to the previous one's, then through the previous camera without its jitter.
    const Matrix4 toPreviousView =
        Matrix4::Rotation(Inverse(previous.rotation)) * Matrix4::Translation(m_camera.position - previous.position);
    const Matrix4 previousProjection = previous.GetUnjitteredProjection(size);
    const Texture& history = *m_history[1 - m_next];
    Texture& resolved = *m_history[m_next];
    {
        auto pass = context.BeginRenderPass({.target = &resolved});
        pass.PushFragmentUniforms(
            0, ResolveUniforms{.reprojection = previousProjection * toPreviousView * inverseCurrent,
                               .toPreviousView = toPreviousView * inverseCurrent,
                               .inverseProjection = Inverse(projection),
                               .viewSize = {size.x, size.y, 1.0f / size.x, 1.0f / size.y},
                               .params = {m_camera.jitter.x / size.x, m_camera.jitter.y / size.y,
                                          std::clamp(settings.historyWeight, 0.0f, 0.98f), m_reset ? 0.0f : 1.0f}});
        const std::array inputs{FullscreenInput{&hdr, m_pointSampler.get()},
                                FullscreenInput{&depth, m_pointSampler.get()},
                                FullscreenInput{&history, m_linearSampler.get()}};
        m_resolvePass->Draw(pass, inputs);
    }
    m_previous = m_camera;
    m_reset = false;
    m_next = 1 - m_next;
    ++m_frame;
    // Into its own texture, so the sharpening is never fed back into history, where it would compound, and with the
    // frame's own alpha in place of history's depth.
    auto pass = context.BeginRenderPass({.target = m_sharpened.get()});
    pass.PushFragmentUniforms(0,
                              Vector4{1.0f / size.x, 1.0f / size.y, std::clamp(settings.sharpness, 0.0f, 1.0f), 0.0f});
    const std::array inputs{FullscreenInput{&resolved, m_pointSampler.get()},
                            FullscreenInput{&hdr, m_pointSampler.get()}};
    m_sharpenPass->Draw(pass, inputs);
    return m_sharpened.get();
}

} // namespace Spot
