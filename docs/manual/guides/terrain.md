# Terrain

A terrain is ground made from a heightmap instead of a modeled mesh. However large it is, it stays cheap to draw: the
ground near the camera is as detailed as the heightmap, and farther ground is drawn coarser, without cracks or popping.

## Making a heightmap

Export a heightmap from a terrain tool, or write one from code, as an `.r16` file: a square grid of 16-bit samples,
little-endian, row after row, 0 for the lowest ground and 65535 for the highest. Sides of 33, 65, 129, 257, 513, 1025
or 2049 samples (32 times a power of two, plus one) fit the terrain's patches exactly. Put it with your assets; it is
imported as a Heightmap asset.

## Placing a terrain

1. Add an entity, and a **Terrain** component to it.
2. Give it the heightmap, and its **size**: meters along X and Z, and the height of the highest samples. The ground
   starts at the entity's position, its first sample there, and spreads along +X and +Z. Do not rotate or scale the
   entity; the terrain ignores both.
3. Give it its look: the **first layer**'s color and normal maps cover the ground, every **tile size** meters; the
   **second layer** covers slopes steeper than **slope start** (wholly past **slope end**, in degrees), as rock on
   cliffs; the **third layer**, a color without a normal map, covers gentler ground lower than **low height** (wholly
   **low blend** meters under it), as sand on a shore.
4. Add a **Terrain Collider** with the same heightmap and size, so things stand on it and rays hit it.

**Blend sharpness** says how layers meet: at 0 they fade into each other evenly; toward 1 each layer's brighter
texels show through first, so grass meets rock along the stones and sand fills the gaps between them.

## Making it look natural

One texture repeated over a large terrain reads as a carpet. Give the first layer patches so the ground varies the way
a field does:

- **Dryness** dries that share of the first layer, in **dry color**, keeping its texture's grain.
- **Bareness** shows bare ground, in **bare color**, through the first layer: in its texture's darkest gaps first, so
  soil peeks between the grass before it takes over.
- **Patch size** says about how wide the patches are, in meters, and **variation seed** moves them.
- **Macro variation** drifts the brightness of the whole ground, so its textures' repeats do not show as a grid from
  afar.

Both colors are what the texture becomes at its average brightness: pick them as the ground looks from a few meters
away.

**Detail distance** says how far each level of detail reaches: larger keeps more detail farther, for more triangles.

## Growing plants

Add a **Terrain Foliage** component to the terrain's entity, and a **layer** to it for each kind of plant: bushes,
ferns, flowers, pebbles. Each layer scatters its **mesh**, with its **material**, wherever its rules allow:

- **Density**: how many grow per 100 square meters where they grow thickest; **min scale** and **max scale** vary their
  size, and every plant is turned its own way.
- **Terrain layers** (1 for the first layer, 2 for the second, 4 for the third, added up), **max slope** and **min
  height** and **max height** say where it grows: ferns on the first layer under 25 degrees, heather on rock.
- **Clump size** and **clump coverage** gather it in clumps instead of spreading it evenly.
- **Avoids bare** keeps it off bare ground, and **dryness** draws it to green (below 0) or dry (above 0) ground.
- **Align to ground** leans it with slopes, and **sink** plants it into the ground so it does not float.
- **Sway** bends it in the wind: how far, in meters, it bends a meter above its foot, more higher up. The component's
  **wind direction**, **wind strength** and **gust speed** say how the wind blows.
- **LODs** give simpler meshes for plants far away, and **cull screen size** says how small a plant may look before it
  is left out: small plants vanish nearer than large ones.

**Excluded entities**, **boxes** and **discs** keep plants off roads, floors and yards. Plants grow around the camera
as it moves, the same ones every time, and cost little however many there are; they have no colliders, so use it for
what players walk through, and entities for trees and rocks they should bump into.

## From code

`Terrain::GetHeight()` and `GetNormal()` give the ground under any point, without graphics, as for placing things on
it or keeping a character above it. `GetLayer()` says which layer covers it, as for footstep sounds, and
`GetVariation()` how dry and bare it is, as for growing grass that thins out where the soil shows.
