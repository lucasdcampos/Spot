# Exposure and post-processing

Spot renders scene lighting into HDR and uses AgX by default to retain highlight color and shadow detail. Add a
`PostProcessing` component to control the scene's exposure, bloom and color grading. Keep contrast at one while
balancing lights; exposure adjusts overall brightness and indirect lighting determines how readable shadows are.

Automatic exposure meters the image and adapts as the camera enters or leaves an interior. `exposure` remains a
multiplier on the metered result: two adds one stop. The player's display brightness is applied separately, so
automatic metering does not cancel their preference. Turn `autoExposure` off for a fixed artistic exposure.

`minExposure` and `maxExposure` limit how far metering can darken or brighten the view. `lightAdaptation` controls
entering brighter light and `darkAdaptation` entering darkness; larger rates respond faster. Set either to zero to
hold adaptation in that direction. The first valid frame and camera cuts snap to their target. Games can call
`SceneRenderer::ResetExposure()` for smaller cinematic cuts that automatic detection cannot identify.

`exposureLowPercentile` and `exposureHighPercentile` choose the retained luminance range, from zero to one; the
default discards the darkest and brightest five percent. This reduces how much a small lamp or a very dark object
changes the whole image. `exposureCenterWeight` favors the image center; zero weights the image evenly. Black
backgrounds do not contribute. Each editor viewport adapts independently. Orthographic 2D views keep fixed exposure
unless a `PostProcessing` component enables metering; pixel-perfect views always keep fixed exposure. Devices
without compute retain the sky-based fallback.

Use energy-conserving bloom at a low intensity for a restrained lens glow, and adjust grading after lighting and
exposure. Keep vignette off while evaluating illumination so it does not obscure dark corners.

Rendering settings use GTAO to ground nearby surfaces in creases. `ambientOcclusionRadius` sets its world-space
reach, `ambientOcclusionIntensity` its strength, and `ambientOcclusionThickness` restrains the assumed depth of thin
occluders. Start with the defaults before raising intensity. `ambientOcclusionSlices` and `ambientOcclusionSteps`
trade GPU time for less noise; the maximum quality selects four slices and eight radial steps per side.

With ambient occlusion enabled, `contactShadows` supplements the sun's shadow map with short screen-space rays.
`contactShadowLength` controls their reach in meters and `contactShadowThickness` the assumed depth of occluders.
Small thickness reduces false shadows but can miss thin objects. `contactShadowSteps` defaults to 12 and reaches 16
at maximum quality. These shadows fade at screen edges and affect the selected sun's direct lighting.

## Temporal antialiasing and reflections

`temporalAntialiasing` jitters the camera a fraction of a pixel each frame and blends the frames, which steadies
shimmering highlights, thin foliage and distant fences that multisampling leaves. Things that move on their own or
come into view take the current frame where the depth shows they changed. `temporalHistoryWeight` sets how much of
the past is kept: higher is smoother, lower responds faster. `temporalSharpness` restores the detail blending softens;
zero leaves it soft. Call `SceneRenderer::ResetTemporalHistory()` after a cut to a similar view, which the depth
comparison could take for the same one.

With temporal antialiasing on, `screenReflections` reflects what is on screen in smooth surfaces such as wet floors,
polished metal and car paint, over the reflection probes and the sky. Surfaces rougher than
`screenReflectionRoughness` reflect probes and the sky only. `screenReflectionDistance` limits how far rays reach in
meters, `screenReflectionThickness` how deep an object is assumed to be, and `screenReflectionSteps` trades GPU time for
fewer missed hits. What is off screen or hidden falls back to the probes, so place probes where reflections matter.
The maximum quality turns both on.

## Bounced light

An `IrradianceVolume` component fills a box with probes that capture the light around them, so surfaces inside it
pick up the color of what is near them and grow darker under cover, instead of taking the sky's even light. Size the
box to the playable area around buildings and choose `probesX`, `probesY` and `probesZ` for about one probe every two
to four meters. Keep probes out of walls and floors, where they see through them. Interiors still look best with a
`ReflectionProbe`, which takes precedence inside its box. The volume captures a few probes each frame
(`irradianceProbesPerFrame` in the rendering settings) until each has been captured once, then refreshes them a sixth
of a probe a frame; call `Refresh()` when the lighting changes, as at another
time of day, or turn on `refreshContinuously` so moving objects change the light around them.
