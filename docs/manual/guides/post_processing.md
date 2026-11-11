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
