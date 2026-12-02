# Terrain

Ground made from a heightmap rather than modeled: a `Terrain` component draws it, a `TerrainCollider` makes it
solid, and both read the same `Heightmap` asset, so what is drawn and what is collided with agree.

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
  Each view keeps its patches in an instance buffer of its own, by view index, as `Prepare()`'s contract asks.
- **Geomorphing.** Over the last 30% of its range, a level's vertices slide toward the next level's grid, every other
  one onto its neighbor (CDLOD), so a patch meets a coarser neighbor without cracks and levels change without popping;
  skirts hide what is left where a level's neighbor is two levels coarser. Levels follow the camera the frame is seen
  through in every view, `SurfaceDrawContext::camera`, so shadows fall from the same ground that is drawn. The
  surface's shadow revision changes as that camera moves a quarter of a patch, so lamps keep their shadows of it while
  it stays.
- **The map.** A texture as large as the heightmap holds, at each sample, the ground's normal along X and Z (its Y
  follows, as the ground always faces up) and how much the second and third layers cover there, from `TerrainLook`'s
  slope and height rules, made on the CPU when the look's rules change, with mipmaps. The fragment shader
  (`terrain.frag.hlsl`) reads it once, then each layer's textures, projected from above every `tileSize` meters, only
  where the layer shows, and shades the result with `ShadeOpaqueSurface()`. The map and the first two layers' color and
  normal maps take the custom surface's five texture slots; the third layer, color only, takes a sixteenth slot, 15,
  past the lit pass's own; its shader defines `SURFACE_LIGHTING_EXTRA_TEXTURE`, so the light and probe buffers, which
  come after a shader's textures, move up one register.

A surface's GPU resources belong to the device of its first `Prepare()`; another device makes them again.

## In scenes: Terrain and TerrainCollider

`Terrain` (`scene/rendering/terrain.h`) places a heightmap with its first sample at the entity's world position,
spanning `size.x` along X and `size.z` along Z, and `size.y` up; rotation and scale are not applied. `DrawScene()`
draws each one's surface, made again when its heightmap, position, size or detail changed; its look changes in place.
`GetHeight()` and `GetNormal()` answer the ground under a point without graphics, for gameplay.

`TerrainCollider` (`scene/physics/collider.h`) gives the entity's body a `ShapeKind3D::HeightField` of the same
heightmap and size. The Jolt backend (`physics/jolt/jolt_shapes.cpp`) builds one shape per heightmap and size, padding
grids that are not square, or not a multiple of its blocks, with samples that collide with nothing, at the bits per
sample that keep it within a centimeter. Height fields cannot be dynamic: a Rigidbody that is not kinematic leaves
them out, with a warning.

Heightmaps whose columns and rows less one are multiples of 32 fit the patches exactly; others draw a little past their
last sample, at its height.

## Tests

`tests/terrain_tests.cpp` covers reading, importing and sampling heightmaps, the component's heights, and rays and a
ball against the collider; `tests/gpu_tests.cpp`'s terrain case draws one lit, shadowed, and coarser from afar.
