#pragma once

#include "spot/core/ids/asset_id.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace Spot {

class AssetManager;
class Scene;
class Archive;

// Prefabs, and the heightmaps of scenes' terrains.
void RegisterSceneAssets(AssetManager& assets);

// Scenes are not shared assets: each call makes a new scene from the asset, whose asset references load through the
// manager. Null, after logging why, when the asset is missing or not a scene.
std::unique_ptr<Scene> InstantiateScene(AssetManager& assets, AssetId id);
std::unique_ptr<Scene> InstantiateScene(AssetManager& assets, std::string_view path);
// Reads the first component of this type directly from an imported scene's document, without instantiating it.
// The archive retains asset ids without loading their content, suitable for map catalogs and loading screens.
bool ReadSceneComponent(AssetManager& assets, AssetId scene, std::string_view type,
                        const std::function<void(Archive&)>& read);
// The same for a prefab's root component, optionally returning its entity's name.
bool ReadPrefabComponent(AssetManager& assets, AssetId prefab, std::string_view type,
                         const std::function<void(Archive&)>& read, std::string* entityName = nullptr);

namespace Assets {

// Through the running application's asset manager. Null, after logging why, when there is no manager or the scene
// cannot be instantiated.
std::unique_ptr<Scene> InstantiateScene(std::string_view path);

} // namespace Assets

} // namespace Spot
