# Terrain

Ground made from a heightmap rather than modeled: a `Terrain` component draws it, a `TerrainCollider` makes it
solid, and both read the same `Heightmap` asset, so what is drawn and what is collided with agree. A
`TerrainFoliage` grows plants over it.

## Heightmaps

`Heightmap` (`engine/spot/assets/heightmap.h`) is a grid of 16-bit samples, columns along X and rows along Z, from 0 at
the lowest to 1 at the highest; what size and height they take in the world is the terrain's to say. Heightmap assets
are imported from `.r16` files (`import/importers/heightmap_importer.cpp`): square grids of little-endian 16-bit
samples, row after row, as terrain tools export them, their side read from the file's size. They are loaded with or
without graphics (`RegisterHeightmapAssets()`, which `RegisterSceneAssets()` calls), as dedicated servers need the
ground too.

`Heightmap::Sample()` interpolates across each cell's two triangles, split from its first corner to the opposite one,
which is how Jolt's height fields split them and how the terrain's patches are indexed: heights asked of the
heightmap, drawn and collided with are the same, within Jolt's quantization of a centimeter. `SampleNormal()` gives
the normal from central differences a sample apart.

## Drawing: TerrainSurface

`TerrainSurface` (`engine/spot/render/terrain_surface.h`) is a custom surface (see
[Custom surfaces](rendering.md#custom-surfaces)), so it is lit, shadowed, casts shadows and is in the camera's depth as
meshes are, built on the public graphics API alone.

- **One patch, instanced.** Every patch is the same grid of `PatchCells` (32) by 32 cells, with a skirt along each
  edge, in one vertex and index buffer. Each patch is an instance: its corner and size, the distances over which it
  morphs, and how far its skirts hang. The vertex shader (`terrain.vert.hlsl`) raises it by the heights, read from a
  storage buffer with the heightmap's triangle interpolation.
- **A quadtree of levels.** The finest patches are as fine as the heightmap; each level up is twice as large.
  `Prepare()` walks the tree for every view: a node is left out when wholly behind one of the view's planes, against
  its own lowest and highest heights (kept per node and level, so culling is tight), and split while the camera is
  nearer than its children's range, `detailDistance` patches of their size. A view of a large terrain draws a few
  hundred thousand triangles, wherever the camera is, and a shadow cascade or a probe's face only the patches it sees.
  Each view keeps its patches in an instance buffer of its own, by view index, as `Prepare()`'s contract asks. What
  the water's quadtree shares with it, the level count, the tests against the view and the pipelines kept per pass,
  is in `render/surface_patches.h`.
- **Geomorphing.** Over the last 30% of its range, a level's vertices slide toward the next level's grid, every other
  one onto its neighbor (CDLOD), so a patch meets a coarser neighbor without cracks and levels change without popping;
  skirts hide what is left where a level's neighbor is two levels coarser. Levels follow the camera the frame is seen
  through in every view, `SurfaceDrawContext::camera`, so shadows fall from the same ground that is drawn. The
  surface's shadow revision changes as that camera moves a quarter of a patch, so lamps keep their shadows of it while
  it stays.
- **The map.** A texture as large as the heightmap holds, at each sample, the ground's normal along X and Z (its Y
  follows, as the ground always faces up) and how dry and how bare its first layer is there, from `TerrainVariation`'s
  noise (`core/math/noise.h`), made on the CPU when the patches change, with mipmaps. The fragment shader
  (`terrain.frag.hlsl`) reads it once and works out at every pixel which layer covers there, from `TerrainLook`'s
  slope and height rules as `TerrainLook::GetCover()` does on the CPU, then reads each layer's textures, projected from
  above every `tileSize` meters, only where the layer shows, and shades the result with `ShadeOpaqueSurface()`. The
  map and the first two layers' color and normal maps take the custom surface's five texture slots; the third layer,
  color only, takes a sixteenth slot, 15, past the lit pass's own; its shader defines `SURFACE_LIGHTING_EXTRA_TEXTURE`,
  so the light and probe buffers, which come after a shader's textures, move up one register. No slot is left, which
  is why the rules are worked out per pixel rather than stored, and why more ground comes from the patches rather than
  from more layers.
- **Patches and blending.** Each layer's brightness against its texture's average, read from its last mip, says where
  its texels stand higher. Dry ground keeps the first layer's grain in `dryColor`; bare ground shows in its darkest
  gaps first, and in those of the same texture read again 7.3 times larger and turned, which also breaks up the repeats
  of the first layer, more so farther away, where they line up in rows. Where layers meet, `blendSharpness` raises
  each one's higher texels over the others and sharpens the shares, so edges follow the textures' detail; a layer with
  no share keeps none. `macroVariation` drifts the brightness of everything with the materials' value noise
  (`material_detail.hlsl`). Gameplay reads the patches with `Terrain::GetVariation()`, which samples the same noise.

A surface's GPU resources belong to the device of its first `Prepare()`; another device makes them again.

## In scenes: Terrain and TerrainCollider

`Terrain` (`scene/rendering/terrain.h`) places a heightmap with its first sample at the entity's world position,
spanning `size.x` along X and `size.z` along Z, and `size.y` up; rotation and scale are not applied. `DrawScene()`
draws each one's surface, made again when its heightmap, position, size or detail changed; its look changes in place.
`GetHeight()`, `GetNormal()`, `GetLayer()` and `GetVariation()` answer the ground under a point without graphics, for
gameplay.

`TerrainCollider` (`scene/physics/collider.h`) gives the entity's body a `ShapeKind3D::HeightField` of the same
heightmap and size. The Jolt backend (`physics/jolt/jolt_shapes.cpp`) builds one shape per heightmap and size, padding
grids that are not square, or not a multiple of its blocks, with samples that collide with nothing, at the bits per
sample that keep it within a centimeter. Height fields cannot be dynamic: a Rigidbody that is not kinematic leaves
them out, with a warning.

Heightmaps whose columns and rows less one are multiples of 32 fit the patches exactly; others draw a little past their
last sample, at its height.

## Foliage: TerrainFoliage

`TerrainFoliage` (`scene/rendering/terrain_foliage.h`) grows layers of meshes over the `Terrain` of its entity, as
plants, the way terrain tools paint details, but by rules rather than by hand: each `FoliageLayer` has a density per
100 square meters, scales, how much it leans with the ground and sinks into it, the terrain layers it grows on (by the
same `Terrain::GetLayer()` sounds use), the steepest slope and the heights it takes, clumps from fractal noise, and how
it takes to the first layer's bare and dry patches (`Terrain::GetVariation()`), off excluded boxes, discs and floors.

- **Cells, grown on demand.** The ground is cut into square cells of `cellSize` meters. `Grow()` makes a cell's plants
  from a hash of its coordinates, the seed and the layer, every candidate taking the same random draws whatever its
  fate, so a cell grows the same plants every time and changing a rule leaves the others in place: nothing is saved,
  and every machine grows the same. `Draw()`, which `DrawScene()` calls for every view, grows the cells around the
  view's camera, those within one cell's side at once and two more per view, and drops those well out of reach; with
  none grown yet, as when a map starts, it grows them all at once, and `GrowAround()` does so for a view drawn once,
  as a capture or a loading screen. Reach is a layer's own: the distance at which its largest plants would look
  `cullScreenSize` small to the camera. Only cells over the terrain are grown, however far a narrow view could see,
  and candidates are rejected by what costs least first: off the terrain, out of their clumps, then the ground's
  height, slope, layer and patches.
- **Clumps and patches cover what they say.** Fractal noise is mostly middling, so thresholding it at `1 - coverage`
  would cover far less than asked. `GetNoiseCover()` thresholds it at its quantile instead, from a table of its values
  sorted once per number of layers (`GetFractalNoiseQuantile()`), so a clump coverage of 0.3 covers about 30% of the
  ground, as the terrain's `dryness` and `bareness` do.
- **A buffer per cell.** A cell keeps its plants as `MeshInstance`s in one storage buffer: per layer, a run of
  instances for each level of detail, all of them with the first mesh's bounds and the level's range of screen sizes,
  so exactly one level shows at any size. Each run the camera could see at its level's sizes, judged from the nearest
  and farthest of its bounds, is a `Renderer3D::DrawMeshInstances()` command, which the shaders cull plant by plant;
  a view costs the CPU a command per cell, layer and level near the camera, not per plant. Runs out of the camera's
  view (`Renderer3D::GetViewProjection()`) are left out, but for those casting shadows within 80 meters, whose shadows
  may fall in it; reflection probes capture what the camera's view keeps.
- **Growing again.** What growing depends on (the layers, seed, cell size, exclusions, the terrain's heightmap,
  placement, size and look) is kept with the cells, and any change drops them all, to grow again from the next view.
  A new device does the same. Plants have no colliders.
- **Wind.** Each layer's `sway` goes into its instances, and `Draw()` hands the renderer the component's wind
  (`Renderer3D::DrawWind()`), its time kept in `OnUpdate()`, so plants bend in its gusts, in their shadows too.

## Tests

`tests/terrain_tests.cpp` covers reading, importing and sampling heightmaps, the component's heights, layers and
patches, the noise, foliage growing by its rules, and rays and a ball against the collider; `tests/gpu_tests.cpp`'s terrain cases draw one lit,
shadowed, and coarser from afar, its dry and bare patches, and foliage drawn over it, after a case drawing instances
from a buffer of the caller's.
