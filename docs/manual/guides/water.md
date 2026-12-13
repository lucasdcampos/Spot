# Water

A `WaterBody` makes a sea, a lake or a pond: waves, reflections of the sky and the sun, what is under the surface seen
through it, bent, dimmed and tinted by every meter, foam, and the view from under it. Add it to an entity:

```cpp
auto& sea = scene.CreateEntity("Sea");
sea.GetTransform().SetPosition({0.0f, -7.0f, 0.0f});
sea.GetTransform().SetScale({4000.0f, 1.0f, 4000.0f});
auto& water = sea.AddComponent<Spot::WaterBody>();
water.look = Spot::WaterLook::Sea();
```

The surface is the unit square on the entity's XZ plane that its scale stretches, as a plane mesh is drawn, at the entity's
height and turned about Y as the entity is. It has no collider: ask it where its surface is, and decide what floats or
splashes.

```cpp
if (water.Covers(position)) {
    const float depth = water.GetDepthAt(position);   // meters under the surface, with waves; 0 or less above it
    const Spot::Vector3 normal = water.GetNormal(position);
}
```

## Looks

`WaterLook::Sea()` is a coastal sea, clear and a little green, with swells, whitecaps and surf; `WaterLook::Lake()` is a
murky lake with small waves and no foam. Start from one and change what you need:

| Field | What it does |
| --- | --- |
| `absorption` | How fast each color is lost per meter: red goes first, so deep water is blue; silt and algae lose blue too, and the water is green or brown |
| `scatterColor`, `murkiness` | The color of the water's own light, which follows the sun, the sky and the night, and how quickly what is seen through it clouds |
| `waveHeight`, `wavelength` | The significant wave height (a calm sea is half a meter, a lake some centimeters) and the dominant wavelength (a sea's forty times the height when 0) |
| `windDirection`, `directionSpread` | Where the waves go, in degrees from +X toward +Z, and how widely they scatter around it |
| `waveCenter`, `waveStretch`, `waveConvergence` | For a sea round an island: with convergence 1 the waves go to the center (stretched along X by the stretch, for an island longer than wide), so they meet every coast head-on, crests along it; each wave comes in groups of its own size and place, with crests that bend a little, so the sea is not a set of endless lines |
| `choppiness`, `rippleStrength`, `waveSpeed` | How sharp the crests are, how strong the small waves are, and the speed of time for them |
| `foam`, `shoreFoam` | How much of the sea is white and how much foam lines the shore |
| `refraction`, `caustics` | How much the waves bend what is seen through the water, and how strongly the sun's light is gathered on the bottom |
| `edgeSoftness` | Meters over which the water fades out where it meets ground or what stands in it |

`cellSize` and `detailDistance` on the component set how fine its triangles are near and how far each level of detail
reaches; the defaults suit a sea or a pond.

## Stirring

Things stir the water, and it ripples as water does: rings spread, meet and fade, and foam lingers.

```cpp
water.Disturb(foot, 0.15f, -0.03f);              // presses it down 3 cm over 15 cm: a ring leaves it
water.Wake(previousFoot, foot, 0.2f, -0.004f);   // along a path, as a body wading or a hull does
water.AddFoam(position, 0.4f, 0.5f);
water.Splash(position, 1.0f);                    // what a crate falling in does; 0.25 is a shot
```

The ripples are kept in two grids that follow the main camera: a fine one, 25 meters across, for what happens close, and
a wide one, 128 meters across, for what spreads far, such as the wash of a rotor or an explosion. Calm water costs nothing.

## Over what, and what it needs

Water draws over what the opaque meshes, terrain, sky and clouds drew, which it reads. `SceneRenderer` does this as it
is; with `Renderer3D` directly, the target must be a texture, single-sample or keeping its samples (`keepSamples`).
Water shows in the main view, not in reflection probes or mirrors.

Surfaces of your own can draw over the scene the same way: `CustomSurface::DrawsOverScene()` returns true, and
`DrawLit()` is given `SurfaceDrawContext::sceneColor` and `sceneDepth`.

See [Water](../../internals/water.md) for how it works.
