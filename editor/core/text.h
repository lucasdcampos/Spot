#pragma once

#include <string>
#include <string_view>

namespace Spot::Editor {

// A name from code as words: "castsShadows" as "Casts Shadows", "DirectionalLight" as "Directional Light" and
// "HDRColor" as "HDR Color".
std::string MakeDisplayName(std::string_view name);

} // namespace Spot::Editor
