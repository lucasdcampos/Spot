#pragma once

#include "spot/graphics/texture_asset_format.h"

namespace Spot::Detail {

// Linear ORM levels with fourth-moment roughness in green and sqrt(normal variance) in alpha.
// The normal image may have a different resolution. Its unit vectors are averaged over each level's footprint.
std::optional<TextureFile> GenerateRoughnessMips(const Image& orm, const Image& normals, bool mipmaps);

} // namespace Spot::Detail
