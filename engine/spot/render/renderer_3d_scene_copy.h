#pragma once

#include "spot/graphics/graphics_device.h"
#include "spot/graphics/pipeline.h"
#include "spot/graphics/render_context.h"
#include "spot/graphics/shader.h"
#include "spot/graphics/texture.h"

#include <memory>

namespace Spot::Detail {

// What the main view drew so far, kept in a texture of its own with its mip levels, for the surfaces that draw over the
// scene to read as they bend and tint what is behind them (see CustomSurface::DrawsOverScene()).
class SceneCopier {
public:
    explicit SceneCopier(GraphicsDevice& device) : m_device(device) {}

    // Copies the single-sample source, pixel for pixel, and makes the mip levels of the copy, which stays valid until
    // the next call. Null when the copy could not be made.
    const Texture* Copy(RenderContext& context, const Texture& source);

private:
    GraphicsDevice& m_device;
    std::unique_ptr<Texture> m_color;
    std::unique_ptr<Shader> m_vertexShader;
    std::unique_ptr<Shader> m_fragmentShader;
    std::unique_ptr<Pipeline> m_pipeline;
    std::unique_ptr<Sampler> m_sampler;
};

} // namespace Spot::Detail
