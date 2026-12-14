#include "spot/render/font.h"

#include "spot/core/debug/log.h"
#include "spot/core/io/file_io.h"
#include "spot/core/io/paths.h"
#include "spot/graphics/graphics_device.h"
#include "spot/render/text_layout.h"

#include <utility>
#include <vector>

namespace Spot {

std::unique_ptr<Font> Font::Load(GraphicsDevice& device, const std::filesystem::path& path, float pixelSize) {
    const auto bytes = ReadFileBytes(path);
    if (!bytes) {
        Log::GetEngineLogger().Error("Could not open font '{}'", PathToUtf8(path));
        return nullptr;
    }
    auto font = LoadFromMemory(device, *bytes, pixelSize);
    if (!font) {
        Log::GetEngineLogger().Error("Could not load font '{}'", PathToUtf8(path));
    }
    return font;
}

std::unique_ptr<Font> Font::LoadFromMemory(GraphicsDevice& device, std::span<const std::byte> data, float pixelSize) {
    auto atlas = FontAtlas::Create(data, pixelSize);
    return atlas ? Create(device, std::move(*atlas)) : nullptr;
}

std::unique_ptr<Font> Font::Create(GraphicsDevice& device, FontAtlas atlas) {
    auto texture = device.CreateTexture(atlas.GetImage(), false, TextureFormat::Rgba8);
    if (!texture) {
        return nullptr;
    }
    return std::unique_ptr<Font>(new Font(std::move(atlas), std::move(texture)));
}

Font::Font(FontAtlas atlas, std::unique_ptr<Texture> texture)
    : m_atlas(std::move(atlas)), m_texture(std::move(texture)) {
}

Font::~Font() = default;

Vector2 Font::MeasureText(std::string_view text) const {
    return Spot::MeasureText(m_atlas, text);
}

} // namespace Spot
