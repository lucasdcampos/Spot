#include "spot/render/auto_exposure.h"

#include "spot/core/debug/log.h"
#include "spot/core/debug/profiler.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/render_context.h"

#include "exposure_clear.comp.h"
#include "exposure_histogram.comp.h"
#include "exposure_reduce.comp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Spot {

std::unique_ptr<AutoExposure> AutoExposure::Create(GraphicsDevice& device) {
    if (!device.GetCapabilities().compute) {
        return nullptr;
    }
    auto exposure = std::unique_ptr<AutoExposure>(new AutoExposure());
    const auto pipeline = [&](const ShaderDesc& desc) {
        const auto shader = device.CreateShader(desc);
        return shader ? device.CreateComputePipeline({.shader = shader.get()}) : nullptr;
    };
    exposure->m_clear = pipeline(Detail::Shaders::ExposureClearComp);
    exposure->m_histogram = pipeline(Detail::Shaders::ExposureHistogramComp);
    exposure->m_reduce = pipeline(Detail::Shaders::ExposureReduceComp);
    exposure->m_bins = device.CreateBuffer({.usage = BufferUsage::Storage, .size = 256 * sizeof(std::uint32_t)});
    exposure->m_sampler = device.CreateSampler({.filter = TextureFilter::Nearest});
    for (auto& history : exposure->m_history) {
        history =
            device.CreateTexture({.width = 1, .height = 1, .format = TextureFormat::Rgba16Float, .storage = true});
        if (history) {
            // Half-float 1: history is safe to sample even before the first valid metering frame.
            device.UploadToTexture(*history, std::array<std::uint16_t, 4>{0x3c00, 0, 0x3c00, 0});
        }
    }
    if (!exposure->m_clear || !exposure->m_histogram || !exposure->m_reduce || !exposure->m_bins ||
        !exposure->m_sampler || !exposure->m_history[0] || !exposure->m_history[1]) {
        Log::GetEngineLogger().Error("Could not create automatic exposure");
        return nullptr;
    }
    return exposure;
}

void AutoExposure::SetView(const Camera3D& camera, const void* identity) {
    if (!m_view || m_viewIdentity != identity || Distance(m_view->position, camera.position) > 10.0f ||
        Dot(m_view->GetForward(), camera.GetForward()) < 0.5f || m_view->orthographic != camera.orthographic ||
        std::abs(m_view->fieldOfView - camera.fieldOfView) > 0.1f ||
        (camera.orthographic && std::abs(m_view->orthographicSize - camera.orthographicSize) >
                                    std::max(0.1f, m_view->orthographicSize * 0.25f))) {
        Reset();
    }
    m_view = camera;
    m_viewIdentity = identity;
}

const Texture* AutoExposure::Render(RenderContext& context, const Texture& hdr, const AutoExposureSettings& settings,
                                    float deltaSeconds) {
    SPOT_PROFILE_SCOPE("AutoExposure::Render");
    const auto finite = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
    const float minimum = std::clamp(finite(settings.minExposure, 0.25f), 1e-4f, 65504.0f);
    const float maximum = std::clamp(finite(settings.maxExposure, 8.0f), minimum, 65504.0f);
    const float low = std::clamp(finite(settings.lowPercentile, 0.05f), 0.0f, 0.99f);
    const float high = std::clamp(finite(settings.highPercentile, 0.95f), low + 0.001f, 1.0f);
    const std::uint32_t width = hdr.GetWidth();
    const std::uint32_t height = hdr.GetHeight();
    const std::uint32_t stride = std::max({1u, (width + 255) / 256, (height + 143) / 144});
    const std::uint32_t gridWidth = (width + stride - 1) / stride;
    const std::uint32_t gridHeight = (height + stride - 1) / stride;

    struct Metering {
        std::array<std::uint32_t, 4> sizes;
        Vector4 settings;
    };

    struct Adaptation {
        Vector4 limits;
        Vector4 timing;
    };

    context.BeginGpuTimer("Auto exposure");
    {
        auto pass = context.BeginComputePass({.buffers = {m_bins.get()}});
        pass.BindPipeline(*m_clear);
        pass.Dispatch(1);
    }
    {
        auto pass = context.BeginComputePass({.buffers = {m_bins.get()}});
        pass.BindPipeline(*m_histogram);
        pass.BindTexture(0, hdr, *m_sampler);
        pass.PushUniforms(0, Metering{{width, height, gridWidth, gridHeight},
                                      {static_cast<float>(stride),
                                       std::clamp(finite(settings.centerWeight, 0.75f), 0.0f, 1.0f), 0, 0}});
        pass.Dispatch((gridWidth + 15) / 16, (gridHeight + 15) / 16);
    }
    {
        auto pass = context.BeginComputePass({.textures = {{m_history[m_next].get()}}});
        pass.BindPipeline(*m_reduce);
        pass.BindTexture(0, *m_history[1 - m_next], *m_sampler);
        pass.BindStorageBuffer(0, *m_bins);
        pass.PushUniforms(0, Adaptation{{minimum, maximum, low, high},
                                        {std::clamp(finite(settings.lightAdaptation, 3.0f), 0.0f, 100.0f),
                                         std::clamp(finite(settings.darkAdaptation, 1.0f), 0.0f, 100.0f),
                                         std::clamp(finite(deltaSeconds, 0.0f), 0.0f, 1.0f), m_reset ? 1.0f : 0.0f}});
        pass.Dispatch(1);
    }
    context.EndGpuTimer();
    const Texture* result = m_history[m_next].get();
    m_next = 1 - m_next;
    m_reset = false;
    return result;
}

} // namespace Spot
