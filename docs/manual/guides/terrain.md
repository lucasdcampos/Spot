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

## From code

`Terrain::GetHeight()` and `GetNormal()` give the ground under any point, without graphics, as for placing things on
it or keeping a character above it. `GetLayer()` says which layer covers it, as for footstep sounds, and
`GetVariation()` how dry and bare it is, as for growing grass that thins out where the soil shows.
