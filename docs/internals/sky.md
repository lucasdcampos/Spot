# The sky, clouds, stars and the moon

The `Sky` component draws an atmosphere lit by the scene's sun (see [Rendering](rendering.md)). The same shader
(`render/shaders/sky.frag.hlsl`) draws stars and a moon at night and thin layers of high clouds, low clouds lie over
the land, drawn over the scene, and a `Weather` component changes them over time. None of them needs an asset or a
mesh: they are noise and hashes evaluated for each pixel, so any game gets
a moving sky by adding components and setting them in its scene. The atmosphere, the sky's uniforms and how its light
is exposed are shared by the sky's and the clouds' shaders, in `render/shaders/include/sky.hlsl`.

## The atmosphere

The air is an Earth-like atmosphere, 60 km thick over a planet 6360 km across, with Bruneton's (2017) coefficients
for air a fifth denser and the haze of an ordinary clear day (five times his cleanest air's, which alone leaves the
sky a deep, almost spacelike blue and the sun bare):
molecules, which scatter blue the most (Rayleigh); haze, which scatters all colors alike, mostly forward (Mie,
Cornette-Shanks phase), and makes the glow around the sun; and a layer of ozone around 25 km up, which scatters nothing
but takes orange light, so the sky overhead stays blue while the sun sets and twilight turns it deep blue rather than
gray. It is integrated as Hillaire (2020) does:

- Two tables, built on the CPU (`render/atmosphere.cpp`) the first time a thickness and tint are asked for and kept:
  the **transmittance**, what crosses the air from any height in any direction (256 by 64, Bruneton's
  parameterization), and the **multiple scattering**, for each height and sun height the light scattered twice or more
  toward a point (32 by 32): the light scattered once toward it from 64 directions, with the ground's reflection, and
  the share the air around scatters again, whose series is summed in closed form. `SkyRenderer::PrepareTables()`
  uploads them as half floats when the sky's thickness or tint changes.
- Each pixel of the sky marches its ray through the air in 24 steps that start short near the viewer, and at each adds
  the sunlight that reaches the point (the transmittance table) through each phase, and the multiple scattering,
  dimmed by the air between it and the viewer, integrated over the step in closed form. The moon lights it the same
  way, from opposite the sun.

The CPU computes the same from the same tables (`Atmosphere`) to light the scene: the sunlight that reaches the ground,
the sky's irradiance and, for the fog, its light toward the horizon. So what is drawn and what lights the scene agree,
and the constants of `atmosphere.cpp` and `sky.hlsl` must match. The sky is drawn as its radiance times pi, in the units
surfaces are shown in, so its brightness against the sunlit ground is the real one, with nothing scaled to make up
for light left out.

Outdoor diffuse sky lighting adds up to 30% of the upward irradiance missing from the surface-normal irradiance to approximate
interreflection and keep faces turned away from the sun readable. Sky visibility and material occlusion still
limit this fill, which fades out on downward-facing surfaces; direct lighting and reflections retain their directional response.

## The sun

The sun's disc is `sunSize` in angular radius, about half a degree by default. Its light is the
sunlight that crossed the air spread over its solid angle, so it is as bright as the real one for its size, capped at
4000 times that sunlight for half floats and the bloom, and darker and redder toward its edge (limb darkening). Its
edge is a pixel wide. Into an HDR target that is all: the air's haze draws the aureole around it, and the bloom, with
`BloomSettings::conserveEnergy`, spreads it into a gradual halo as a lens does, as wide and bright as the sun is
bright, so it is a small, sharp disc in a soft glow rather than a white patch. Targets that are not HDR have no bloom,
so the sun spills into a glow and a halo of its own there, a few degrees wide, and its disc shows the hue of its light
at full brightness. As it sets, the light crossing the air reddens and fades, and the disc and the glow with it. The
offscreen GPU check `HDR sun cores stay brighter than their halo under strong warm sunlight` reads linear HDR pixels at
ordinary and high sun intensity.

The sun also casts softer shadows the farther they fall from what casts them, as wide as its disc says (see Shadows in
[Rendering](rendering.md)).

### Comparing changes to the sky

The GPU test `The sky is captured in fixed reference views over a day` renders a gray floor with spheres and a post,
fogged and exposed by the sky as games set it up, at six times of day (noon, afternoon, golden hour, sunset, twilight
and night), toward the sun and away from it, and at noon straight up and down onto the shadows, into
`build/<preset>/tests/sky_references/`. Capturing them before and after a change to the sky, the exposure, the fog or
the shadows shows what it changed.

## Clouds

Add `Clouds` beside the `Sky` (any entity does; the first active one is drawn) and set it in the inspector or in code:

```cpp
auto& sky = scene.CreateEntity("Sky");
sky.AddComponent<Spot::Sky>();
auto& clouds = sky.AddComponent<Spot::Clouds>();
clouds.coverage = 0.6f;      // 0 clear, 1 overcast
clouds.cumulus = 0.7f;       // 0 sheets, 1 heaps
clouds.height = 1200.0f;     // meters above the ground (Y 0)
clouds.size = 600.0f;        // about how wide a cloud is, in meters
clouds.cirrus = 0.3f;        // high fibers of ice
clouds.windDirection = {1.0f, 0.0f, 0.3f};
clouds.windSpeed = 15.0f;    // meters per second
```

There are three layers. The low clouds, at `height` and up to `thickness` above it, are heaps (cumulus), sheets
(stratocumulus, stratus) or a mix; they stay where they are as the camera moves and can be flown over and, drawn as a
volume, through. They are not a slab: each cloud has its own base, height and size, so neighbors stand at different
altitudes and only the tallest, where the weather gathers them, reach the top of the layer. Far above them are two thin
layers drawn by the sky's own shader (`sky.frag.hlsl`), in every view: altocumulus at 5 km, rounded cloudlets in rows
and patches with ragged edges that join into a gray veil (altostratus) as `altocumulus` nears 1, and cirrus at 9.5 km,
fibers of every length drawn out along the wind and bent by its eddies, which join into a faint veil. Both sit higher
when the low clouds would rise into them (`GetLayerAltitudes()`).

### Where the low clouds are, and of what kind

What the low clouds' layer, their volume and their shadows all read is in `include/cloud_shapes.hlsl`, so the three
show the same clouds. It looks up a tiling texture of noise made on the CPU the first time a process draws clouds
(`render/cloud_noise.cpp`): smooth noise, lumpy with cells, for the shapes, `size` wide; finer cells, the billows,
that carve their edges into rounded lumps; finer smooth noise, the wisps, that frays them instead as `softness`
rises; and wide noise for the weather. Each channel is equalized, spread evenly from 0 to 1, so `coverage` is about the
share of the sky they cover.

- **The weather** (`GetCloudWeather()`) reads the wide noise twice: as regions, tens of clouds across, and as clusters
  of a few. Together they push the coverage up and down by most of its range, clearing whole regions, gathering others
  into dense masses and leaving isolated clouds between. Where clusters gather, the air rises and clouds heap up:
  the local kind is `cumulus` moved by them, so heaps and sheets share the sky.
- **The shapes** (`GetCloudShape()`) read the shape noise twice: coarser, turned and stretched, for large formations,
  long streets and broad masses, and at their own scale for single clouds, more of the first for sheets, which spread
  with them, and more of the second for heaps, which stand apart. The single clouds are looked up through a warp, smooth
  noise a couple of clouds across that pushes their outlines about, so they are not blobs of noise cut at a level.
- **How tall, and how high up** (`GetCloudExtent()`): where the underside and the top of the cloud over a point are,
  as shares of `thickness`. The deeper inside a shape, the taller a heap, and the more the weather gathers them; sheets
  stay low and flat. Each cloud also has its own height and its own base, from two fields of about a cloud's width read
  from the weather noise at other scales (`HeightScale`, `BaseScale`): most are low and a few tower, and a base may
  stand up to `BaseLift` of the thickness above the layer's altitude, wavering a little about that, so the bases of
  neighbors are not level. The tops are lumpy with the billows. Under an overcast sky the clouds join into one deck,
  thick everywhere, with a level base. `GetCloudCeiling()` bounds how high any top can be, for the layer's rays. The
  volume reads a cloud's own two fields once for each step of a ray and shares them with the marches toward the light
  from there, which also leave out the lumps, as they only shade.
- **Over time**, the wind's `offset` carries everything along, and each field moves at its own velocity besides
  (`WeatherDrift`, `WarpDrift`, `ShapeDrift`): the weather crosses the clouds, so they grow entering a region that
  gathers clouds and wane leaving it, and the warp and single shapes slide under the formations, so outlines bulge,
  split and merge. `SkyClouds::time`, which `Clouds` moves on as the scene updates and saves with it, drives it,
  passed as how far a field moving at 1 m/s has moved in the noise.

### As a layer

Where no volume is drawn, `Renderer3D` draws them in the view's pass after the opaque surfaces
(`render/shaders/clouds.frag.hlsl`), as a heightfield: each shape stands as a dome between its own underside and its
top, as tall as the volume's clouds fill (`DomeHeight` of the extent), carved in from its edges as the volume's billows
carve those (`ColumnErosion`) and frayed by fine wisps (`FrayDepth`), lumpy with billows. Each pixel's ray steps through
the slab they stand in, up to a couple of clouds across, from the base from below, from the highest top the weather
makes there from above, or from the camera among them, and finds where it first goes between a cloud's underside and
its top (`GetMargin()`): the base of a cloud overhead, the side of one beside it, or a top. That point is found between
the steps where the ray went in and looked up again twice, and the cloud the view crosses from there is added up at
three points that move with it, so the steps never show as bands and thin edges let the sky through. Below, the slab
of an overcast sky is filled as the volume's is. The point is lit as the volume's clouds are: the light reaches it
through the domes toward the light, its own under a high sun and its neighbors' under a low one, so sides facing the sun
are lit and the others shaded; the billows over it mottle the bases, and a lump toward the light shades the one beside
it. The shader writes the depth of that point, so what is nearer, a mountain or an aircraft, hides them, and they hide
what is beyond, such as the ground seen from above. Transparent meshes come after them, so glass shows them through it.
Where a pixel spans much of a cloud they fade into their average, and far away into the haze, which the sky behind
them shows.

### How they are lit

They are lit as the sky is, by the sunlight that crossed the air down to their altitude
(`Atmosphere::GetSunTransmittance()` with an altitude), so they redden later than the ground and stay lit a little
after the sun sets for it, and through the veils of the thin layers above them; once the sun lights none of them, by
the moon's light (`GetCloudLighting()`). Light scattered in a cloud goes through three octaves, ever less dimmed and
ever more evenly, through a phase that scatters mostly forward (`GetScattering()` in `include/clouds.hlsl`), so
seen from below their thick parts are gray and their thin edges bright, glowing in front of the sun. The sky's light
from above (`SkyLighting::skylight`) and the ground's from below light them too. At night they hide the stars.

The thin layers are seen through the air in front of them: most of the sky's blue comes from the air below them, which
stays in front, and their light crosses that air, dimmed and reddened toward the horizon. They hide the sun's disc
behind them and the stars.

### Their shadows, and an overcast sky

Clouds shade what is under them from the sun and the moon. For each directional light, the lit shaders
(`GetCloudShadow()` in `surface_lighting.hlsl`, which every mesh and custom surface goes through) follow the light's ray
from the point up to the lower part of the layer, look up the same weather and shapes, with the layer's edge erosion,
and dim the light the deeper inside a cloud the ray crosses it, by an optical depth of about 1 for thin sheets up to 3
for tall heaps, so the blue sky still lights what thin clouds shade. The veils of the thin layers dim it everywhere,
as they come straight through. They drift with the clouds, need no shadow map, and leave the light from all around as
it is. What is above the clouds, or lit from within a couple of degrees of the horizon, is not shaded.
`SkyRenderer::GetCloudShadowUniforms()` and `Bind()` hand the lit pass the clouds and their noise (slot 13).

As clouds cover the sky, the light from above turns from the sky's blue to the gray of their bases: `GetCloudOvercast()`
says how overcast they leave it, from 0 to 1, and the sky's light captured for the scene's lighting, which leaves the
moving clouds out, turns toward the light an overcast sky's bases send down by that much (`overcast` in the clouds'
uniforms). The capture is made again only when that crosses one of 16 steps, kept as the clouds' coverage of the
lighting sky (`GetLightingSky()`). Under an overcast sky the clouds' shade deepens too, up to 2.5 times, so the sun
casts almost no shadows and the gray light from all around lights the scene.

### As a volume

With `Renderer3DConfig::volumetricClouds` (`volumetricClouds` in the rendering settings, on by default for games),
the main view of an HDR target draws the low clouds as a volume between `height` and `height + thickness`, which a
camera flies through and mountains rise into. `SkyRenderer::RenderVolumetricClouds()` does it before the view's pass,
in three steps:

- **March** (`clouds_volume.frag.hlsl`), at half the view's size: each ray crosses the layer from where it enters it
  to where it leaves it, or to the camera's depth (`RenderCameraDepth()`, which ambient occlusion often drew already),
  a step about every 60 m, from 20 to 40 of them, so crossings overhead cost less than those toward the horizon; the
  blend over frames evens out what so few steps skip. At each, the weather is read once, and the density built in three levels (`GetCloudDensity()`), each
  working only within what the one above made, so the inside of a cloud varies as much as its edges while details
  never move the clouds:
  - the **macrostructure** (`GetMacroDensity()`) places them and sizes them from the layer's weather and shapes: heaps
    rise from a base of their own that sets in within a few meters and round off toward their tops, sheets have softer
    bases and flatter tops, and an overcast sky is one sheet nothing carves through; the smooth swells of a 32³ tiling
    volume of noise (`GetCloudVolumeNoise()`, a `TextureType::Texture3D`) raise some parts into towers and hollow
    others out, and lift and lower the underside (`BaseRagged`) so it is not a plane. The wind carries the upper parts
    farther (`Shear`), so tall clouds lean downwind;
  - the **mesostructure** (`ApplyMesostructure()`): its billows raise bulges and dig cavities, little at the base and
    more toward the irregular tops, less in sheets, and thin the inside unevenly;
  - the **microstructure** (`ApplyMicrostructure()`): its fine billows, swirled by the billows as turbulence would,
    fray the edges into wisps and leave thinner pockets.

  Both finer levels rise through the clouds over time (`BillowRise`, `ChurnRise`), so they churn as they drift. They
  fade out where a pixel spans more than one of their waves, since the volume has no mipmaps, and then take what they
  would on average, known since the noise is equalized, so clouds keep their mass and silhouette near and far. The
  constants of each level are at the top of the shader, named after it. Each step in a cloud marches four steps toward
  the light, under the same weather, to find how much cloud shades it, dimmed more than the view is so the middle of
  a large cloud lies in its own shade; seen away from the light, the folds of the sunlit side darken ("powder",
  Schneider 2015). The sky's light from above and the ground's from below light it too, by how high up each cloud's
  own height the point is, a little fainter toward its base and in dense pockets, with a share of the sunlight the cloud field scatters about, so no side of a cloud is
  black by day. Far away, the air between them and the camera gives them the color of the sky toward the horizon, so
  they lose their contrast, then fade into it slowly, to nothing before the farthest the rays reach (90 km); the fog
  takes them as it does the layer.
- **Resolve** (`clouds_resolve.frag.hlsl`): each frame starts its rays a different share of a step along (interleaved
  gradient noise turned by the frame), and blends a tenth of what it finds with the frames before. Where a pixel's
  clouds were a frame ago comes from where its ray enters them, moved by the camera and against the wind; what was
  there is kept within the colors around the pixel now, so nothing lingers once hidden. A camera that jumps over a
  kilometer, or a change of size, starts over.
- **Composite** (`clouds_composite.frag.hlsl`), in the view's pass where the layer would be drawn: each pixel takes the
  four nearest pixels of the clouds, weighted by how alike the distances they were marched against are to its own, so
  they do not bleed over the edges of what is in front of them, and blends them over the opaque surfaces.

Reflection probes and views that are not HDR still draw the layer, which has the same shapes.

`Clouds` moves its offset and time every update; `GetOffset()`/`SetOffset()` and `GetTime()`/`SetTime()` save and
restore where they are and how they have changed, and both are saved with the scene. Without a scene, set
`SkyData::clouds` (`SkyClouds`) on what `Renderer3D::DrawSky()` takes.

## Weather

`Weather` (`scene/rendering/weather.h`) turns the scene's `Clouds` from one `CloudCover` to another: Clear, Few,
Scattered, Broken and Overcast. Each cover is a range of coverage, density, kind and thin layers (`GetLook()`), picked
within by the seed and how many times the weather has changed, so a cover looks a little different each time; changing
`cover` blends from what the clouds are to the new look over `transitionTime`, with a smootherstep, which grows clouds
from their cores rather than fading them in. With `changes`, after a duration between `minDuration` and `maxDuration`
it moves to the cover next to it, more often toward the middle, and now and then stays, all from the seed, so the same
seed gives the same weather. It leaves the clouds' altitude, size, thickness and wind as they are. As a `Replicated`
component on an entity with a `NetworkObject`, it sends its state and where the clouds are, so every machine shows the
authority's. Games match the rest of the scene to it with `Clouds::GetOvercast()`.

## Stars and the moon

Once the sun is a few degrees below the horizon, stars come out on the `Sky`: at most one per cell of a grid over the
sky, most of them faint, tinted from blue to orange, a pixel or so wide at any resolution (smaller than a pixel, a
star spreads its light over it), twinkling with time. They turn around `starAxis` by `starRotation`; a day cycle sets
the rotation from the time of day, a turn a day, so they wheel across the night with the sun's path. A full moon,
`moonSize` in angular radius, rises opposite the sun with darker seas and a faint glow, and the air near the horizon
dims both. `starBrightness` or `moonSize` at 0 hides them; a sky without a sun shows stars but no moon.

The moon also lights the scene, `moonBrightness` times as bright as a full moon looks to eyes used to the dark: a
directional light from its disc, through the air as the sun's is, so it reddens low and casts the shadows once the sun
has set, and the faint blue sky its light scatters, drawn and captured as the sun's (`GetSkyRadiance()` gives both).

Clouds, stars and the moon's disc are drawn only: the sky's light that `Renderer3D` captures to light the scene leaves
them out, so they move every frame without capturing it again.

### Comparing changes

The GPU test `Clouds are captured in fixed reference views` renders the same clouds (coverage 0.5, density 0.85,
1200 m up, 600 m wide, 1000 m tall, no wind, and the component's default thin layers) from six fixed views into
`build/<preset>/tests/cloud_references/`: below at noon, below toward a low sun, at sunset, toward the horizon, from
above and from inside the layer, each after twelve frames, so the blend over frames has evened out the noise; as a
volume, and as the layer under the same names with `layer_` before them. Capturing them before and after a change to
the clouds shows what it changed, view by view.

## Where to start

- `engine/spot/scene/rendering/clouds.h`, `weather.h` and `sky.h`: the components.
- `engine/spot/render/sky_data.h`: `SkyClouds` and `SkyNight`, what the renderer draws, and `GetCloudOvercast()`.
- `engine/spot/render/shaders/sky.frag.hlsl`: `GetStars()`, `GetMoon()`, and the thin layers, `GetCirrus()` and
  `GetAltocumulus()`.
- `engine/spot/render/shaders/include/cloud_shapes.hlsl` and `engine/spot/render/cloud_noise.cpp`: where the low clouds
  are and of what kind, for all that draws or shades them; `include/clouds.hlsl`, their uniforms and lighting.
- `engine/spot/render/shaders/clouds.frag.hlsl`: the layer, drawn by `SkyRenderer::DrawClouds()` between the opaque
  and the transparent meshes.
- `clouds_volume.frag.hlsl`, `clouds_resolve.frag.hlsl` and `clouds_composite.frag.hlsl`: the volume, from
  `SkyRenderer::RenderVolumetricClouds()` and `CompositeClouds()`.
- A `DayCycle` component can rotate celestial objects with the time of day.

Sky occlusion expands its sampling footprint with the height of the cover read from the overhead depth map
(twice the gap, with the existing minimum radius). Narrow elevated canopies therefore leave much of the sky
visible, while broad roofs still occlude it. The normal offsets this footprint toward the side the surface faces.

Diffuse outdoor sky light has a gain of 2.5 on upward and lateral surfaces, fading to 1 on downward surfaces,
to approximate the indirect bounces missing from the rasterized scene. Covered surfaces use the ground light
scaled once by its reflectance, rather than twice. Direct sunlight, sky appearance and reflections keep their intensity.
