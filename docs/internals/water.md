# Water

Water is a custom surface (see [Rendering](rendering.md)) drawn over what the opaque scene drew, with waves from a sea's
spectrum, a simulation of what stirs it, and a component that ties them to a scene. The files:

- `render/water_waves.h` — `WaterLook` (what a body of water looks like and how it moves) and `WaterWaves`, the tables of
  waves made from it, evaluated on the CPU for what floats or splashes in it and by the shaders for what is drawn.
- `render/water_ripples.h` — `WaterRipples`, the simulation of what stirs the surface, on the CPU.
- `render/water_surface.h` — `WaterSurface`, the custom surface: the quadtree of patches, the uniforms, the textures.
- `render/surface_patches.h` — what its quadtree shares with the terrain's: levels, view tests, pipelines per pass.
- `render/shaders/water.vert.hlsl`, `water.frag.hlsl`, `water_underwater.frag.hlsl`, `include/water_common.hlsl`.
- `scene/rendering/water_body.h` — `WaterBody`, the component, which `DrawScene()` draws and which games stir.

## Drawing over the scene

`CustomSurface::DrawsOverScene()` marks a surface whose `DrawLit()` runs in a pass of its own, after the opaque meshes,
surfaces, sky and clouds (the main view only: probe captures and mirrors leave it out). Before that pass,
`Renderer3D` copies the color the first pass resolved into a texture of its own with a chain of mip levels
(`Detail::SceneCopier`), makes sure the opaque depth is available as a single-sample texture (the camera depth that
ambient occlusion and clouds read, drawn only if nothing drew it), and opens a pass over the same targets, keeping
their samples when the target is multisampled (so the target's `keepSamples` must be set, as `SceneRenderer`'s are).
`SurfaceDrawContext::sceneColor` and `sceneDepth` hold the two, and the lights, shadows, sky, probes and fog are bound
as for any surface. Water writes its depth, so particles drawn after it are hidden by it and soft against it.

Writing the final color itself, rather than blending, lets the shader take the scene's color per channel (each color is
lost at its own rate through water), blur it by mip level, bend where it is read, and fade the surface out where it
meets what is opaque with no blending mode involved. Where the camera is under the surface, a fullscreen pass first
puts the water's fog over the scene, and the surface is then drawn as a window onto the sky.

## The waves

`WaterWaves::Configure()` makes two tables from the look, following one spectrum: the sea's fully developed one, whose
amplitude is proportional to the wavelength (constant steepness) up to its peak and cut off beyond it, scaled so four
standard deviations of the surface are the look's wave height. The 24 larger waves, from twice the peak wavelength down
to a fiftieth of it, are Gerstner's: points go round in circles, which gathers crests and spreads troughs, and the
determinant of the horizontal displacement (`gathering`) falls below 1 where crests fold over, which is where foam
forms. The 24 ripples go on from there down to a centimeter or two and only tilt the surface, so a pixel can add many
more than a vertex can. Waves are dispersive (`omega² = g k (1 + (k / 363)²)`), their directions spread around the wind's
by their length, and their phases are drawn from the look's seed, so every machine makes the same sea.

By default the larger waves are plane waves going where the wind does. Near an island that runs along some coasts, so
with `waveConvergence` 1 they all go to `waveCenter` instead: a wave's phase is then `-k (R + s) - omega t + phase`,
where `R` is the distance from the center in ellipses `waveStretch` times as wide along X as along Z (to follow an island
longer than it is wide) and `s` bends its crests a little, differently for each wave. The local direction of the wave is
the gradient of that phase, which gives the slopes and the displacement their direction; the phase at the shader's origin
is no longer needed, so `GetPhases()` gives each wave's phase alone. Crests then run along every coast, head-on, as swell
bends round an island, rather than along some of them.

Waves that all go to one point would be rings, each with no end, one behind another, which no sea is. So each of those
waves also comes in groups, made of two bands laid over the water: a band is a cosine of the offset from the center along
a wavenumber vector of its own (its length a few to a dozen wavelengths of the wave, the two at about a right angle, with
a phase and a direction drawn from the seed), and a wave is `GroupGain * (GroupFloor + (1 - GroupFloor) * smoothstep(0.03,
0.5, a * b))` of what it would be, `a` and `b` being the bands from 0 to 1. Where both are high the wave is strong, where
either is low it is weak, so a wave is broken into patches of its own size and place, and the whitecaps its crests make
come in patches too. The same bands' sines move the crests (`meanderA`, `meanderB`, from the sea's `directionSpread`,
more for shorter waves) and so tip the way the wave goes, a few degrees for the long swell and more for the wind's chop,
so no two waves run along the coast alike. The bands travel at the group speed, half the wave's own, so groups pass
through the sea slowly while the waves pass through them; `GetPhases()` hands the shader each band's phase, wrapped in
double precision as it does the waves'. `GroupGain` is chosen so the groups keep the wave's energy (the mean of its
square is 1), and `GetGain()` gives it for tests. They are the same on the CPU (`GetGroups()`) and in the vertex shader.

The vertex shader adds the larger waves, the pixel shader the ripples. Each wave fades out as it nears what the cells
(vertex) or the pixel footprint (pixel) can resolve (Nyquist: a wave is resolved from four samples a wavelength to two),
and the slope variance that fades goes into the roughness, as the sum of the squares of the lost slopes, so far water
keeps its sun glitter and does not shimmer. This is also why there is no aliasing along a shore at a distance.

Waves are worked out relative to a point near the camera, kept to a grid of 128 meters, with each wave's phase at that
point computed on the CPU in double precision and wrapped (`WaterWaves::GetPhases()`), so a sea stays steady a
kilometer from the world's origin and after hours.

`WaterWaves::GetHeight()` inverts the displacement by walking back four steps from the point, which is exact enough for
anything that floats. `WaterBody::GetHeight()` adds the simulated ripples.

## The surface

`WaterSurface` draws the unit square its entity's transform makes (position, rotation about Y and scale in X and Z, as
`PlaneMesh` is drawn) as the patches of a quadtree, as `TerrainSurface` draws ground: the same 16 by 16 cells for every
patch, selected by the distance of their boxes to the camera, with vertices that slide to the next level's grid
(geomorphing) as the distance nears the level's range, so levels meet without cracks and change without popping. A sea
20 km wide takes a few hundred patches; a pond a handful. Vertices outside the rectangle are clamped onto its edge.

The pixel shader (`water.frag.hlsl`) works out, from above:

1. **Normals**: the larger waves' slope from the vertex shader, plus the ripples a pixel resolves, modulated by wind
   gusts (a noise drifting downwind), plus the slope of the stirred ripples of the two grids.
2. **Roughness** from the unresolved slope variance, over a base GGX roughness of 0.06.
3. **Lighting** by `LightSurface()` with water's 2% reflectance: the sky and probes, the sun's glitter through GGX, lamps,
   shadows on the surface, and screen-space reflections of the previous frame where the view has them.
4. **Refraction**: the bottom point is found from the scene depth, the refracted ray's end is projected back to the screen
   for the wavy and flat normals, and the difference bends where the scene color is read (rejected where something
   in front would show through). Murk and depth blur it by reading a mip level.
5. **Absorption** per color by Beer-Lambert over the path through the water and the path of the sun's light to the
   bottom, plus **in-scattering** from the water's scatter color lit by the sky and the sun: all there is where the
   water is too deep to see the bottom, so it follows the sky, the sun and the night.
6. **Caustics** (two ridged noise layers crossing and drifting, gathered along the sun's direction to the bottom, faded
   with depth, the sun's strength and the clouds' shade) multiply the bottom's color.
7. **Foam**: where crests fold (`gathering`), along shores (the water's depth over the scene, with a swash that moves it
   in and out) and from the stirred grids, broken into bubbles by noise.
8. **Edges**: the water fades into the scene by its depth over it, so no line shows along a shore or around what stands in
   the water; this is what stops a transparent plane from shimmering where it meets ground, since no two depths are
   compared with an equal test. Foam is drawn over the fade.

From under the surface it is a window onto the sky (refracted by Snell's law, total internal reflection outside it) and a
mirror of the water's own color.

## Stirring

`WaterRipples` simulates the wave equation on a square grid that follows a point (`WaterBody` follows the main camera),
kept in the world's cells wrapped over its memory so moving only clears the cells that come in. Each cell holds a height
and a speed, which two passes move (speeds from the heights around, then heights from the speeds, which is stable), and
foam, which fades. Only tiles (16 by 16 cells) that move or are next to ones that do are worked on, so calm water costs
nothing; the edges have a sponge so waves do not wrap around, and steps are kept under 0.55 of the time a wave takes to
cross a cell, with frames longer than six such steps slowing the ripples rather than blowing them up.

`WaterBody` has two: a fine one (25.6 m, 10 cm cells) for what happens close and a wide one (128 m, 50 cm cells) for what
spreads far, such as a rotor's wash or an explosion. The state is packed into half floats (height, foam, slope X, slope
Z) and uploaded as a texture only on frames it changed, and the shader reads it at the point's world coordinates with a
repeating sampler, faded toward the grid's edges.

`WaterBody::Disturb()` presses the surface (a foot, a shot), `Wake()` does it along a path (wading, a hull), `AddFoam()`
whitens it and `Splash()` does the first two and the last for something that falls in.

## Costs and limits

- The surface's pass costs a copy of the scene's color with its mip chain, and the opaque depth if nothing drew it. The
  fragment shader runs the full lighting once per water pixel, so it costs about what an opaque pass does where water
  covers the view. The timer "Surfaces over the scene" in the GPU timings covers it.
- With `Renderer3D` used directly, the target must be a texture (not the window), and single-sample or keeping its
  samples; otherwise the surfaces are left out, with a warning.
- Water is not in reflection probes' captures or mirrors, and ripples do not move the geometry: they tilt and whiten it.
- Water casts no shadows; it takes them.
- Objects seen through the surface come from the scene's color, so transparent meshes behind it show in it and in front
  of it are covered by it, which no sorting could change without drawing it twice.

## Tests

`tests/water_tests.cpp` covers the waves (their height, Gerstner's displacement, slopes, the phases handed to shaders),
the simulation (rings, calm, steadiness at any frame length, following a point, packing) and the component.
`tests/water_gpu_tests.cpp` draws a shore under several suns and from under the water into `water_references/` for
comparing changes, checks that stirring changes the picture where it happens and nowhere else, that the sea is not a flat
blue, and that the water holds still along the shore between frames with temporal antialiasing.
