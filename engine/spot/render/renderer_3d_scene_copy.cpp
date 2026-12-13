#include "spot/render/renderer_3d_scene_copy.h"

#include "spot/core/debug/profiler.h"

#include "fullscreen.vert.h"
#include "scene_copy.frag.h"

namespace Spot::Detail {

const Texture* SceneCopier::Copy(RenderContext& context, const Texture& source) {
    SPOT_PROFILE_SCOPE("Renderer3D::CopyScene");
    if (source.GetSampleCount() != 1) {
        return nullptr;
    }
    const std::uint32_t width = source.GetWidth();
    const std::uint32_t height = source.GetHeight();
    const TextureFormat format = source.GetFormat();
    if (!m_color || m_color->GetWidth() != width || m_color->GetHeight() != height || m_color->GetFormat() != format) {
        m_color = m_device.CreateTexture(
            {.width = width, .height = height, .format = format, .renderTarget = true, .mipmaps = true});
        // A pipeline matches the format of the target it draws into.
        m_pipeline.reset();
    }
    if (!m_color) {
        return nullptr;
    }
    if (!m_pipeline) {
        if (!m_vertexShader) {
            m_vertexShader = m_device.CreateShader(Shaders::FullscreenVert);
            m_fragmentShader = m_device.CreateShader(Shaders::SceneCopyFrag);
            m_sampler = m_device.CreateSampler();
        }
        if (!m_vertexShader || !m_fragmentShader || !m_sampler) {
            return nullptr;
        }
        m_pipeline = m_device.CreatePipeline(
            {.vertexShader = m_vertexShader.get(), .fragmentShader = m_fragmentShader.get(), .targetFormat = format});
        if (!m_pipeline) {
            return nullptr;
        }
    }
    {
        // It writes every pixel, so the target needs no clear.
        auto pass = context.BeginRenderPass({.target = m_color.get()});
        pass.BindPipeline(*m_pipeline);
        pass.BindFragmentTexture(0, source, *m_sampler);
        pass.Draw(3);
    }
    context.GenerateMipmaps(*m_color);
    return m_color.get();
}

} // namespace Spot::Detail
