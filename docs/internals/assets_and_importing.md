# Assets and importing

Assets live in two forms. **Source assets** are the files artists and tools make (PNG, glTF, WAV, `.material`,
`.scene` and the rest), under a project's `assets/` folder. **Imported assets** are the engine's own binary formats,
made from the sources, which is all a shipped game loads. Importing is for tools: `spot_import` (`spot::import`,
`engine/spot/import/`) does it, and games never link it.

## Source assets and `.meta` files

Background preload tasks can be finalized with `AdvancePreload(task, budgetMilliseconds)` over successive frames.
It never waits for worker decoding; completed assets stay owned by the task until released. A zero budget processes
at most one prepared asset, while a normal budget bounds a batch between indivisible resource creations. Scene ids
are traversed only when explicitly requested as preload roots: references to restart/menu/next scenes identify
destinations and do not bring those scenes' assets into memory. This also prevents a menu reference from recursively
preloading an entire game before its first frame.

Every source asset has a `.meta` file beside it, committed with it. It holds the asset's `AssetId`, which never
changes, and its import settings. References between assets and from scenes go through ids, so files can be moved
and renamed without breaking anything. Never edit ids in `.meta` files by hand.

The engine, the editor and the tools save every file through `WriteFileText()` and `WriteFileBytes()`
(`engine/spot/core/io/file_io.h`). They write a temporary file beside the target, close and check it, then rename it
over the target, so a write that fails, as on a full disk, leaves the previous file whole rather than a truncated
scene or a `.meta` file without its ids.

Files are recognized by extension (`GetSourceAssetType()` in `engine/spot/assets/asset_type.h`):

| Type | Extensions |
|---|---|
| Texture | `.png` `.jpg` `.jpeg` `.bmp` `.tga` |
| Model | `.gltf` `.glb` `.fbx` `.obj` |
| Material | `.material` (JSON) |
| Sound | `.wav` `.ogg` |
| Font | `.ttf` `.otf` |
| Scene | `.scene` (JSON) |
| Prefab | `.prefab` (one entity tree in scene JSON) |
| Script | `.luau` (UTF-8 source text) |
| Heightmap | `.r16` (square grids of little-endian 16-bit samples; see [Terrain](terrain.md)) |

Folders whose name starts with `.` are skipped. A source can make sub-assets, such as a model's meshes and materials,
which get ids of their own under a key that names the part (`models/house.glb#Roof`).

## The asset database

`AssetDatabase` (`engine/spot/import/asset_database.h`) looks after a source directory and an import directory:

- `Refresh()` finds the sources, gives new ones a `.meta` file and imports the ones that changed into the import
  directory, along with a manifest of what it holds. Ids that clash, as from a file copied with its `.meta`, are
  replaced in the copy. An observer it is given hears of each source before it imports; the editor refreshes on a
  thread of its own while a project opens, and shows which file takes the time.
- Shipped games hold their imported assets in one pak, `assets.pak` in the import directory
  (`engine/spot/assets/asset_pak.h`), which `spot export` and `spot pack` write: a table of the assets, then each one,
  compressed with LZ4 when that saves enough. `AssetManager` reads from it whenever it is there, and from a file per
  asset otherwise, as the editor and `spot run` do; opening one file instead of hundreds halves the time a scene
  such as complex game scenes take to load.
- Imports are cached: a source is imported again only when it, a file it depends on, its settings or its importer's
  version change. `GetChanged()` tells what was imported again, so loaded copies can be reloaded:
  `DevToolsModule::ReloadAssets()` makes them and the assets that refer to them load anew, and
  `DevToolsModule::ReloadAssetReferences()` points a component at the new versions. Shipped games never reload.
- `CreateFolder()`, `Move()`, `Delete()`, `Duplicate()` and `CopyIn()` change sources the way tools do, keeping each
  `.meta` file with its source.
- `ExtractMaterial()` turns a model's material into a `.material` file that can be edited, and `ExtractMaterials()`
  all of a model's at once, into a folder; `RemapMaterialsByName()` replaces a model's materials by the `.material`
  files of the same names; `ExtractTextures()` writes the textures an FBX file holds to files of their own, which the
  model and the materials extracted from it use from then on.

## Importers

Each source type has an importer in `engine/spot/import/importers/` that turns the source into imported files. An
importer has a version; **a change to any imported format bumps its importer's version**, which makes every source
of that type import again. A new source format gets a new importer there.

Import settings live in each `.meta` file, and the editor's inspector edits them: textures choose mipmaps and whether they hold colors (`srgb`, off for data such as LUTs and normal maps), models a
scale, material overrides and settings for their clips (see [Animation](animation.md#clips-of-other-files)), fonts
their sizes, and sounds whether they stream (see [Audio](audio.md)); sounds that do not stream are stored decoded, as
16-bit samples.

Textures with mipmaps whose sides are multiples of 4 are stored block-compressed (`compress`, on by default): BC1,
or BC3 when any pixel is not opaque, a quarter or an eighth of the memory of their pixels, with every mip level made
when importing (averaged as light for colors) rather than when loading. Textures without mipmaps, such as pixel art,
keep their exact pixels. On a GPU that cannot sample those blocks the loader turns them back into pixels. Models'
embedded images are compressed the same way. The block encoder is `stb_dxt`
(`engine/spot/import/importers/texture_compression.cpp`). Averaging alpha makes cutouts such as leaves thin out in the
smaller levels, as their gaps blend in and sink below the cutoff; `keepAlphaCoverage` scales each level's alpha so as
much of it stays at half alpha or more as in the full image, and foliage keeps its density from afar.

An ORM image can set `roughnessNormalImage` to a normal-image path relative to itself. The texture importer tracks
that dependency and builds normal-aware mipmaps: green averages roughness to the fourth power, and alpha stores
the square root of the variance derived from averaged unit normals. Raw moments propagate through the mip chain
so variance is counted once, including odd dimensions and normal images of a different resolution. This replaces
the ORM's unused alpha and forces linear sampling. Compression uses BC3 to retain it; uncompressed imports and
decompression fallbacks preserve every authored level. The texture's `normalVariance` flag identifies this encoding,
so existing textures keep their original interpretation. Models automatically create a filtered ORM sub-asset for
each distinct ORM/normal image pair; shared roughness with different normals remains separate, while the original
image stays available for occlusion and extraction. Model importer version 17 enables these pairs by default.
Version 19 also imports scalar `KHR_materials_clearcoat` factors and thin-sheet transmission from material
`extras.spot.transmission`. Material importer version 9 stores these layers, projected detail normals and macro
variation. The six new floats form an optional binary tail, so old cooked materials retain projection/filtering
and default to no added layers; incomplete tails are rejected. These versions also invalidate the intermediate
18/8 layout, which placed the layers before projection. Direct `Model::Create` copies the same layer factors.

## Loading imported assets

`AssetManager` (`engine/spot/assets/asset_manager.h`) loads imported assets from an import directory, by id or by source
path, and shares each one while something refers to it. The running application has one, reached anywhere through
`Spot::Assets`:

```cpp
auto model = Spot::Assets::Load<Spot::Model>("models/house.glb");
auto texture = Spot::Assets::Load<Spot::Texture>(textureId);
```

`Load()` returns an `AssetRef<T>`, a shared reference that also remembers the asset's id, so components that hold
one save it in scenes (`Archive::Field()` takes `AssetRef` fields through `assets/asset_archive.h`). A reference can keep an id without an asset when
loading failed; saving keeps the id. Assets that need the GPU, such as textures and meshes, only load with a
graphics device.

`AssetManager::GetAssetIds(type, directory)` lists imported assets of a type below a relative source directory,
including its descendants, sorted by source path and then id. The directory is optional; built-in assets are
excluded. It reads the runtime manifest without loading assets or inspecting source files, so shipped games can
discover content such as spawnable prefabs. `RefreshManifest()` makes newly cooked entries available to queries.

Loading has two halves: reading and decoding the asset's file, which needs neither the GPU nor other assets and runs
on any thread, and making the asset, on the thread that loads it. So:

- `LoadAsync<T>(id)` reads and decodes the asset on the job system's threads and returns an `AssetRequest<T>`; the
  next `AssetManager::Update()` after that, which the application calls every frame, makes it, and the request is
  then done (`IsDone()`, `Get()`). What the asset refers to, such as a material's textures, loads when it is made.
- `Preload(ids)` loads the assets and what they refer to at once: wave by wave, the files of a wave are read and
  decoded together on the job system's threads, which tells what they refer to (a material's textures, a model's
  meshes and materials, the ids that scenes and prefabs name), the next wave; then the assets are made from the last
  wave back, so each finds what it refers to ready. It returns what it loaded, which stays loaded while kept.
  `StartPreload(ids)` does the reading and decoding in the background, and `FinishPreload()` makes the assets once
  `IsReady()`, as scenes streamed in do. Loading a scene preloads what it names (`PreloadReferencedBy()`) before
  making its entities; fonts rasterize their
  glyphs while being read, the costliest part of loading them.

A mesh asset can also load as its CPU triangles, `MeshData`, with `AssetManager::LoadMeshData()` or
`Load<MeshData>()`, as mesh colliders need; it loads without a graphics device, and is cached apart from the GPU mesh.

Built-in assets have fixed ids and need no file (`engine/spot/assets/built_in_assets.h`): the cube, sphere and plane
meshes and the grid and checker textures.

Raw files can also be loaded directly, without importing, through `Model::Load()`, `Image::Load()` and the like, for
code that does not use the asset pipeline.

`ScriptSource` assets contain imported source text and a relative source path for diagnostics. They load without
the GPU or a language runtime through `AssetManager::Load<ScriptSource>()`, including from shipped paks. Script
importer version 1 stores a length-prefixed source string and strips an optional UTF-8 BOM. Parsing belongs to the
component that executes it; see [scripting](scripting.md).

`Prefab` assets share serialized entity trees and load without a graphics device. `Scene::Instantiate(prefab)`
creates independent entities and remaps internal entity references. See [Prefabs](prefabs.md) for the source
format, validation, placement options and asset resolution outside an application.

Models preserve their node hierarchy, including empty nodes and local transforms. Each unique mesh becomes
one mesh subasset, whose primitives are submeshes with separate material references. A model's hierarchy and
references load without a graphics device; mesh references keep their ids for serialization. Import scale applies
to both vertex positions and node translations, so it scales the whole hierarchy. A new model importer version
reimports older models automatically, preserving subasset ids by their keys; version 15 added FBX, OBJ and the rig
clips keep, and version 16 inverts the glossiness maps of FBX Phong materials.

## FBX and OBJ models

FBX and OBJ files are read by [ufbx](https://github.com/ufbx/ufbx), only in `spot_import`
(`engine/spot/import/importers/fbx_reader.cpp`): games load imported models, so they never carry the reader, and
`ModelData::Load()` stays glTF. `ReadFbx()` makes the same `ModelData` the glTF reader does, so everything after
reading, the import scale, clip settings, material overrides and sub-assets, is shared in `ImportModel()`.

- ufbx converts every file to meters with Y up (`target_unit_meters`, `target_axes`), scaling geometry and node
  offsets alike rather than giving the top nodes a scale, so a character made in centimeters, as Mixamo's are, comes
  in at its size with the import scale left at 1, and its animations move bones in meters. FBX's pivots,
  pre-rotations and geometric transforms are resolved by ufbx into plain node transforms.
- Faces are triangulated and split into submeshes by material; corners that are alike share a vertex. UVs are
  flipped to the engine's top-left origin, and tangents are made with MikkTSpace, as for glTF. Skins keep the four
  largest weights of each vertex, normalized; each skin cluster is a joint, with `geometry_to_bone` as its inverse
  bind. Blend shapes are skipped with a warning.
- Each animation stack is baked by ufbx to linear keys from 0; channels that hold a bone's bind pose the whole clip
  are dropped. A file with a single stack under a name tools give every animation, such as `mixamo.com` or
  `Take 001`, names its clip after the file, so `Walking.fbx` gives "Walking".
- Materials come from ufbx's PBR mapping of Phong, Lambert, Stingray, 3ds Max and Arnold materials. Separate
  roughness, glossiness and metalness textures are packed into one metallic-roughness texture, glossiness inverted.
  A base color texture replaces the color under it, as in Maya. FBX opacity is unreliable, so a material is
  transparent only for a clear partial opacity, and cutout when its opacity is the base color's own alpha; separate
  opacity textures are not supported.
- Textures are looked for by name beside the model, in `textures/` or `Textures/` beside it, in the `<name>.fbm`
  folder FBX tools extract to, where the file says, and among the project's textures (`ImportContext::FindAsset()`,
  `FindSourceByName()`), before the copy the file may hold. A color texture that is one of the project's sources is
  referred to by its id rather than copied, so editing it changes the model; data textures, such as normal maps, are
  copied, as the project's file may be imported as colors. Texture sub-assets are named after their files, which
  is how `ExtractTextures()` points extracted materials at the files it writes. Missing textures are logged.
- OBJ files read their `.mtl` beside them, which is a dependency of the import.

## Where imports go

- In a project, sources are under `assets/` and imports under `.spot/imported/`, which the editor and `spot run`
  load from.
- `spot cook --out <folder>` and `spot export` import into the game's folder, beside `game.json`, whose
  `importDirectory` points at them.

## Asset types of other layers

Each system registers its loaders on a manager with `assets.RegisterLoader()`, as the scene layer does for prefabs; scenes are not shared assets, and
`InstantiateScene(AssetManager&, AssetId)` (`engine/spot/scene/scene_assets.h`) makes a new one from its imported data
each time, which `AssetManager::ReadImportedData()` gives.

## Foundation references and archive context

`AssetRef<T>` lives in `spot/core/ids/asset_ref.h`, beside `AssetId`. It retains shared ownership and an optional
persistent id without depending on a manager or on any system. `AssetType` is also foundation metadata; loading
and source-format helpers remain in `assets/`. Unresolved references keep their ids when saved.

An archive backend supplies services to field extensions through `GetContext(typeid(T))`; extensions request
one with `archive.GetContext<T>()`. The JSON backend exposes only the context explicitly attached by its caller.
Scene and asset-loading code attach their asset manager there; the core never declares an asset manager.

## Registering loaders on a manager

An `AssetManager` starts without system loaders. Call `RegisterGraphicsAssets(assets, device)`,
`RegisterRenderAssets(assets, device)`, `RegisterAudioAssets(assets)`, `RegisterAnimationAssets(assets)`,
`RegisterScriptAssets(assets)` and `RegisterSceneAssets(assets)` for the systems in use. A graphics device is optional
for registration; without one, the types made on the GPU are registered as unavailable (`AssetLoader::unavailable`).
CPU mesh data remains available without rendering.
`Application` registers scene assets, and each module it runs registers its system's loaders when it starts;
editor projects register them all. Registrations never affect another manager.

A custom `AssetLoader` has a worker-safe `prepare` callback and a `create` callback that runs on the thread calling
`Load()`, `Update()` or `FinishPreload()`. `MakeAssetLoader<T>()` wraps a decoder returning `optional<T>` and a factory
that consumes the decoded data. Register before starting loads and keep captured services alive until the manager
is destroyed. Decoder failures complete asynchronous requests with an unresolved reference instead of leaving work pending.

Loaders also describe prepared references for background preload waves and loaded dependencies for reload propagation.
The manager handles scheduling and caching without constructing types from other systems. Texture and animation binary
schemas belong to their systems; the serialized layouts and importer versions are unchanged.

Asset fields load through `archive.GetContext<AssetManager>()` exclusively. Without that context they retain the id
and remain unresolved, even while an application has a global asset manager. Pass the manager explicitly when loading
scenes, animator controllers and sprite atlases outside the application.

Without a graphics device, textures, meshes and fonts are unavailable: loading one keeps its id and gives nothing,
quietly, without reading its file. A dedicated server loads whole maps this way, and reporting each of their thousands
of drawn assets would bury what matters in its log. With a graphics device, font atlases are prepared on workers. CPU
mesh geometry remains available independently through `AssetManager::LoadMeshData()` for physics.
`tests/asset_loader_tests.cpp` covers the headless boundary.
