#include "spot/assets/asset_formats.h"
#include "spot/assets/heightmap.h"
#include "spot/core/debug/log.h"
#include "spot/import/importers/importer.h"

namespace Spot::Detail {
bool ImportHeightmap(ImportContext& context) {
    const auto bytes = ReadFileBytes(context.GetSourcePath());
    const auto heightmap = bytes ? Heightmap::FromR16(*bytes) : std::nullopt;
    if (!heightmap) {
        Log::GetEngineLogger().Error("A heightmap must be a square grid of 16-bit samples (.r16), at least 2 by 2");
        return false;
    }
    BinaryWriter writer;
    Encode(writer, *heightmap);
    return context.WriteAsset(AssetType::Heightmap, writer);
}
} // namespace Spot::Detail
