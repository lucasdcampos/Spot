# Sky, clouds and weather

A **Sky** component draws the atmosphere, lit by the scene's brightest directional light as the sun: blue by day, red
at sunset, with stars and a moon at night. **Clouds** beside it fill it with clouds, and **Weather** changes them over
time, from a clear sky to an overcast one and back. None of them needs an asset: they are configured in the scene.

## Clouds

Add a **Clouds** component to the sky's entity (any entity does; the first active one is drawn).

- **Coverage** is how much of the sky the low clouds cover, from 0, clear, to 1, overcast. It varies across the sky on
  its own: some regions are clear, others gather clouds, so even a fixed coverage is not the same everywhere.
- **Cumulus** says what kind they are: 0 flat sheets (stratus, stratocumulus), 1 separate heaps (cumulus) that rise
  taller where they gather. Most skies are in between, and it varies across the sky too.
- **Height** is the altitude of their bases above Y 0, **size** about how wide one is, **thickness** how tall the
  tallest heaps rise above it, all in meters. Clouds are not all alike: each has its own height, size and base, so some
  stand low and small, a few tower, and their bases are at different altitudes, between **height** and about
  two-fifths of **thickness** above it. Pick them for what the game needs: clouds an aircraft can reach want a low
  **height** (a few hundred meters) and a modest **thickness**, and a **size** of a few hundred meters keeps them from
  covering the view; real cumulus are a few kilometers up and wide. **Density** is how opaque their thick parts are,
  **softness** how wispy their edges.
- **Altocumulus** and **cirrus** are thin layers far above them, from 0 to 1: patches of rounded cloudlets in rows at
  mid levels, which join into a gray veil as they spread, and fibers of ice higher still, drawn out along the wind.
  Even a sky without low clouds looks less empty with a little cirrus.
- **Wind direction** and **wind speed** carry them along, and they change shape as they go: they grow, merge and break
  up, and their billows churn. Cirrus fibers lie along the wind.

The clouds are lit by the sun through the air, so they turn orange at sunset and stay lit a little after the ground is
in shadow; at night the moon lights them and they hide the stars. They shade the ground under them, more deeply the
thicker they are, and an overcast sky turns the light from above gray and soft.

With **Volumetric clouds** on in the rendering settings, the main view draws the low clouds in depth, so a camera can
fly through them. Without it, as on low settings and in reflections, they are drawn as a layer that is lit as though it
had their depth: the same clouds, in the same places, with sunlit sides and shaded bases, at a fraction of the cost.

## Weather

Add a **Weather** component to change the clouds over time. **Cover** is the weather the sky has: Clear, Few,
Scattered, Broken (more cloud than sky) or Overcast. Changing it turns the clouds to the new cover over
**transition time** seconds. With **changes** on, the weather picks a cover next to the current one on its own, every
**min duration** to **max duration** seconds, and each cover looks a little different each time it comes. The same
**seed** gives the same weather.

The weather sets the clouds' coverage, density, kind and thin layers; their height, size, thickness and wind stay as
you set them on the Clouds component. To match other things to the weather, such as thicker fog or less light on an
overcast day, read how overcast the sky is from the clouds (`Clouds::GetOvercast()`, from 0 to 1).

On an entity with a **Network Object**, the authority's weather, and where its clouds are, is what every player sees.

## From code

```cpp
auto& sky = scene.CreateEntity("Sky");
sky.AddComponent<Spot::Sky>();
auto& clouds = sky.AddComponent<Spot::Clouds>();
clouds.height = 1400.0f;
auto& weather = sky.AddComponent<Spot::Weather>();
weather.cover = Spot::CloudCover::Broken; // turns to it over transitionTime
weather.SetCover(Spot::CloudCover::Clear); // or goes there at once
```
