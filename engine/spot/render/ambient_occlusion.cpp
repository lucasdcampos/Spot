#include "spot/render/ambient_occlusion.h"

#include "spot/core/debug/log.h"
#include "spot/core/debug/profiler.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/render_context.h"

#include "ambient_occlusion.frag.h"
#include "ambient_occlusion_blur.frag.h"
#include "ambient_occlusion_upsample.frag.h"

#include <algorithm>
#include <array>
#include <initializer_list>

namespace Spot {

namespace {

// These mirror the shaders' uniforms.
struct OcclusionUniforms {
    Matrix4 inverseProjection;
    Matrix4 projection;
    Vector4 viewSize;
    Vector4 params;
    Vector4 quality;
    Vector4 contactDirection;
    Vector4 contactParams;
};

struct BlurUniforms {
    Matrix4 inverseProjection;
    Vector4 stepAndSize;
    Vector4 params;
};

} // namespace

std::unique_ptr<AmbientOcclusion> AmbientOcclusion::Create(GraphicsDevice& device) {
    auto occlusion = std::unique_ptr<AmbientOcclusion>(new AmbientOcclusion());
    occlusion->m_device = &device;
    occlusion->m_occlusionPass =
        FullscreenPass::Create(device, Detail::Shaders::AmbientOcclusionFrag, {.targetFormat = TextureFormat::Rgba8});
    occlusion->m_blurPass = FullscreenPass::Create(device, Detail::Shaders::AmbientOcclusionBlurFrag,
                                                   {.targetFormat = TextureFormat::Rgba8});
    occlusion->m_upsamplePass = FullscreenPass::Create(device, Detail::Shaders::AmbientOcclusionUpsampleFrag,
                                                       {.targetFormat = TextureFormat::Rgba8});
    // The shaders load texels; filtering would blend depths across edges.
    occlusion->m_sampler = device.CreateSampler({.filter = TextureFilter::Nearest});
    if (!occlusion->m_occlusionPass || !occlusion->m_blurPass || !occlusion->m_upsamplePass || !occlusion->m_sampler) {
        Log::GetEngineLogger().Error("Could not create ambient occlusion");
        return nullptr;
    }
    return occlusion;
}

const Texture* AmbientOcclusion::Render(RenderContext& context, const Texture& depth, const Camera3D& camera,
                                        const AmbientOcclusionSettings& settings, Vector3 directionalToLight) {
    const std::uint32_t width = depth.GetWidth();
    const std::uint32_t height = depth.GetHeight();
    if (width == 0 || height == 0) {
        return nullptr;
    }
    // Pixels of the depth per texel of the occlusion along each axis.
    const std::uint32_t scale = settings.halfResolution ? 2 : 1;
    const std::uint32_t occlusionWidth = (width + scale - 1) / scale;
    const std::uint32_t occlusionHeight = (height + scale - 1) / scale;
    if (!m_occlusion || m_occlusion->GetWidth() != occlusionWidth || m_occlusion->GetHeight() != occlusionHeight) {
        const TextureDesc desc{
            .width = occlusionWidth, .height = occlusionHeight, .format = TextureFormat::Rgba8, .renderTarget = true};
        m_occlusion = m_device->CreateTexture(desc);
        m_blurred = m_device->CreateTexture(desc);
        if (!m_occlusion || !m_blurred) {
            m_occlusion.reset();
            return nullptr;
        }
    }
    if (scale > 1 && (!m_upsampled || m_upsampled->GetWidth() != width || m_upsampled->GetHeight() != height)) {
        m_upsampled = m_device->CreateTexture(
            {.width = width, .height = height, .format = TextureFormat::Rgba8, .renderTarget = true});
        if (!m_upsampled) {
            return nullptr;
        }
    }
    SPOT_PROFILE_SCOPE("AmbientOcclusion::Render");
    const Vector2 size{static_cast<float>(width), static_cast<float>(height)};
    const Vector2 occlusionSize{static_cast<float>(occlusionWidth), static_cast<float>(occlusionHeight)};
    const Matrix4 projection = camera.GetProjection(size);
    const Matrix4 inverseProjection = Inverse(projection);
    const float orthographic = camera.orthographic ? 1.0f : 0.0f;
    const float radius = std::max(settings.radius, 0.001f);
    const bool contacts = settings.contactShadows && directionalToLight != Vector3{};
    const Vector3 toLight = contacts ? Inverse(camera.rotation) * Normalize(directionalToLight) : Vector3{};
    {
        auto pass = context.BeginRenderPass({.target = m_occlusion.get()});
        // The projection's vertical scale is 1 / tan(fov / 2), or 1 / the half height for orthographic cameras.
        pass.PushFragmentUniforms(
            0, OcclusionUniforms{
                   .inverseProjection = inverseProjection,
                   .projection = projection,
                   .viewSize = {size.x, size.y, 1.0f / size.x, 1.0f / size.y},
                   .params = {radius, std::max(settings.intensity, 0.0f), projection.columns[1].y * size.y * 0.5f,
                              orthographic},
                   .quality = {static_cast<float>(std::clamp(settings.slices, 1u, AmbientOcclusionSettings::MaxSlices)),
                               static_cast<float>(std::clamp(settings.steps, 1u, AmbientOcclusionSettings::MaxSteps)),
                               std::max(settings.thickness, 0.001f), static_cast<float>(scale)},
                   .contactDirection = {toLight.x, toLight.y, toLight.z,
                                        contacts ? std::max(settings.contactLength, 0.0f) : 0.0f},
                   .contactParams = {std::max(settings.contactThickness, 0.001f),
                                     static_cast<float>(std::clamp(settings.contactSteps, 1u,
                                                                   AmbientOcclusionSettings::MaxContactSteps)),
                                     0.0f, 0.0f}});
        const std::array inputs{FullscreenInput{&depth, m_sampler.get()}};
        m_occlusionPass->Draw(pass, inputs);
    }
    // Across, then down, back into the occlusion.
    for (const bool across : {true, false}) {
        auto pass = context.BeginRenderPass({.target = across ? m_blurred.get() : m_occlusion.get()});
        pass.PushFragmentUniforms(0, BlurUniforms{.inverseProjection = inverseProjection,
                                                  .stepAndSize = {across ? 1.0f : 0.0f, across ? 0.0f : 1.0f,
                                                                  occlusionSize.x, occlusionSize.y},
                                                  .params = {radius, static_cast<float>(scale), size.x, size.y}});
        const std::array inputs{FullscreenInput{across ? m_occlusion.get() : m_blurred.get(), m_sampler.get()},
                                FullscreenInput{&depth, m_sampler.get()}};
        m_blurPass->Draw(pass, inputs);
    }
    if (scale == 1) {
        return m_occlusion.get();
    }
    {
        auto pass = context.BeginRenderPass({.target = m_upsampled.get()});
        pass.PushFragmentUniforms(0, BlurUniforms{.inverseProjection = inverseProjection,
                                                  .stepAndSize = {0.0f, 0.0f, occlusionSize.x, occlusionSize.y},
                                                  .params = {radius, static_cast<float>(scale), size.x, size.y}});
        const std::array inputs{FullscreenInput{m_occlusion.get(), m_sampler.get()},
                                FullscreenInput{&depth, m_sampler.get()}};
        m_upsamplePass->Draw(pass, inputs);
    }
    return m_upsampled.get();
}

} // namespace Spot
