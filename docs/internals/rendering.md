# Rendering

Materials can opt into `nearestFiltering` to keep pixel art texels sharp while other materials inherit the
renderer's filtering. This sampler selection is part of material batching and applies to lit, cutout shadow and
camera-depth passes. It is saved for inline and imported materials; existing materials default to the renderer's
filter. Texture mipmaps still limit distant shimmer.

`MeshRenderer` saves materials with asset IDs as references. A material created or painted in code has no
material asset ID and is saved inline, including PBR values and texture asset references. Scene copies and
checkpoints therefore preserve paint and emissive lamp colors. Code-created meshes still need an asset ID to
survive serialization.

For GPU work without a desktop window, use `GraphicsDevice::CreateOffscreen()` and
`BeginOffscreenFrame(colorTarget)`. Default render passes draw into that target until `EndFrame()` submits the
commands. The target must be a single-sample 2D color render target and remain alive for the frame; read it back
after submission. `GetWindowFormat()` supplies the offscreen device's default color format (RGBA, sRGB when
`linearWindow` is enabled). VSync has no effect. See [developer-tool testing](developer_tools.md#testing-without-windows).

Rendering has two layers. The **graphics API** (`GraphicsDevice`, `RenderContext`, `RenderPass`, buffers, textures,
shaders and pipelines, in `engine/spot/graphics/`) is the engine's own, independent of the backends that run it
(Vulkan through NVRHI, or SDL_GPU; see [Backends](#backends)), which never show in public headers. The **renderers**
(`Renderer2D`, `Renderer3D`, `LineRenderer`, with meshes, materials, models, fonts, cameras, lights, skies, shadows and
post-processing, in `engine/spot/render/`) are built only on that public API, so games can do anything they do, or
draw their own way next to them. `SceneRenderer` draws scenes with them.

## The graphics API

`Application` creates the `GraphicsDevice` for its window (`GraphicsConfig` turns graphics off for headless runs).
Each frame, `BeginFrame()` returns a `RenderContext` (null when nothing can be drawn, as while minimized), which opens
`RenderPass`es into the window or into render target textures; `EndFrame()` submits it.

- **Buffers** hold vertices, indices, or data shaders read as a `StructuredBuffer` (`BufferUsage::Storage`), which
  `RenderPass::BindVertexStorageBuffer()` and `BindFragmentStorageBuffer()` bind.
- **Resources**: `CreateBuffer()`, `CreateTexture()`, `CreateSampler()`, `CreateShader()` and `CreatePipeline()`
  return null, after logging why, when the backend rejects them. Uploads (`UploadToBuffer()`, `UploadToTexture()`)
  can happen at any time and reach the GPU before the frame's draws; `UploadMode::Discard` suits data rewritten every
  frame. Backends reuse their upload memory (one command list on Vulkan, one growing transfer buffer on SDL_GPU),
  so many small uploads a frame cost no allocations; on Vulkan they are also submitted together, before the next
  frame or anything that reads back, so loading hundreds of textures is not hundreds of submissions. `DownloadTexture()` reads pixels back, slowly, for tools and tests.
- **Blending**: `None`, `Alpha` (straight alpha), `Additive`, and `Premultiplied` for colors already multiplied
  by their coverage.
- **Pipelines** are immutable: one per combination of shaders, vertex layout, primitive type, blending, culling,
  depth state, target format and sample count, created ahead of time.
- **Passes** clear or keep their targets, can have a depth target, and with several samples resolve into a single
  sample target (`keepSamples` lets a later pass draw more over the samples). They draw into one face and mip level of
  their target (`targetLayer`, `targetMipLevel`), and `RenderContext::GenerateMipmaps()` makes a render target's
  levels from its first. A pass draws into several color targets at once (`additionalTargets`, up to
  `GraphicsCapabilities::maxColorTargets`), as G-buffers need: the fragment shader writes `SV_Target1` and after, and
  its pipelines list their formats in `PipelineDesc::additionalTargetFormats`.
- **Cube textures** (`TextureType::Cube`) are six square faces that shaders sample by direction (`TextureCube`), laid
  out as Direct3D, Vulkan and Metal agree (see `TextureType`). Uploads and downloads hold their faces one after the
  other, and downloads can read any mip level.
- **3D textures** (`TextureType::Texture3D`, `TextureDesc::depth` slices) are volumes that shaders sample by three
  coordinates (`Texture3D`), filtering between slices, as the clouds' noise is. Uploads hold their slices one after the
  other; they are only sampled, so they have no mipmaps, cannot be drawn into or written by compute, and are not
  downloaded. SDL_GPU writes each slice as a depth plane, NVRHI the whole volume as one subresource.
- **Colors** are linear. The window's format is sRGB, so shaders write linear colors and the window encodes them.
- **Formats**: 8-bit RGBA and BGRA, sRGB or not; `Rgba16Float` and `R11G11B10Float` for HDR render targets, which
  hold values above 1 (`SupportsRenderTarget()` tells whether the GPU draws into the packed one); formats of one, two
  or four channels for data (`R8`, `Rg8`, `R16Float`, `Rg16Float`, `R32Float`, `Rg32Float`, `Rgba32Float`,
  `R32Uint`, `Rgb10A2`), as G-buffers and compute passes use; and `Depth32Float`. `GetTextureDataSize()` gives the
  bytes of an image as uploads and downloads hold it. Multisampled targets of any color format resolve into
  single-sample render targets, which later passes sample.
- **Compressed textures** (`Bc1` to `Bc7`, where `GraphicsCapabilities::compressedTextures` says so) store 4x4 pixels
  in 8 or 16 bytes, which the GPU decodes as it samples them. They are never drawn into, so their mipmaps are made
  beforehand, by the tools, and uploaded level by level with `UploadToTextureLevel()`.
- **Capabilities**: `GetCapabilities()` tells what the device does beyond what every device does (compressed
  textures, compute, indirect draws, several color targets, GPU timers, bindless textures); what a device lacks it
  refuses, after logging why, so code checks first and takes another way.

Texture asset files can hold authored RGBA8 mip chains as well as BC blocks. Loaders upload these levels directly.
When a device cannot sample BC textures, every stored level is decompressed to RGBA, preserving the imported
filtering and alpha coverage through the fallback.

### Compute and indirect draws

Where `GraphicsCapabilities::compute` says so (every backend but SDL_GPU's Metal driver, whose resource order the
shader build does not follow yet), `RenderContext::BeginComputePass()` opens a pass that runs compute shaders
(`*.comp.hlsl`, made into a `ComputePipeline`). A pass names what it writes when it begins
(`ComputePassDesc::textures`, mip levels of textures created with `TextureDesc::storage`, and `buffers`), since
SDL_GPU and Vulkan place their barriers there; shaders read sampled textures and storage buffers bound during the
pass, and uniforms. Registers follow SDL_GPU: what the shader reads in `space0`, what it writes at `u#` of `space1`,
uniforms in `space2`. glslang needs the format of the storage textures written, as `[[spv::format_rgba8]]`.

`BufferUsage::Indirect` buffers hold the arguments of draws and dispatches (`DrawIndirectArguments`,
`DrawIndexedIndirectArguments`, `DispatchIndirectArguments`), which compute passes may write, so the GPU sizes the work
of the next passes: `ComputePass::DispatchIndirect()`, and `RenderPass::DrawIndirect()` and `DrawIndexedIndirect()`,
which make up to `maxIndirectDrawCount` draws in one call. This is what GPU-driven rendering (culling on the GPU,
then drawing what survived) is built on.

### Texture tables

Where `GraphicsCapabilities::bindlessTextures` says so (Vulkan, through descriptor indexing), a `TextureTable` holds up
to 65536 textures that shaders index freely: a pass binds one table (`RenderPass::BindTextureTable()`), and draws
pick their textures by numbers their data holds, so they need no texture bound of their own and differ only in data,
as GPU-driven rendering needs. Pipelines that read it are made with `PipelineDesc::textureTable`, and their fragment
shader declares `Texture2D<float4> textures[] : register(t0, space4)`; the table keeps its textures alive, and its
entries can change at any time (`SetTextureTableEntry()`).

### GPU timers

Where `GraphicsCapabilities::timestamps` says so (Vulkan; SDL_GPU has none), `RenderContext::BeginGpuTimer()` and
`EndGpuTimer()` measure the GPU time of what is recorded between them, between passes, and nest.
`GraphicsDevice::GetGpuTimings()` reads them a frame or two later, once the GPU is done with their frame, as the
frame waits for its slot of frames in flight anyway. `Application` times its whole frame as "Frame" and adds every
timing to the profiler as a counter, "GPU Frame (ms)", which the editor's profiler shows with the others. Within
it, `Renderer3D` times its main view's stages ("Shadows", "Ambient occlusion", "Depth prepass", "Clouds", "Opaque"),
probe captures ("Reflection probe", "Irradiance volume") and "Sky lighting", and `SceneRenderer` times "Mirrors",
"Particles", "Temporal antialiasing", "Bloom and tonemapping" and "Interface". Timers of the same name in a frame add
up, as those of several renderers do.

### Backends

The graphics API is the engine's own; backends implement it behind `engine/spot/graphics/graphics_backend.h`, where each
public object holds an implementation the backend derives from. Several backends are built into one program, and
the device picks one when it is made, from `GraphicsConfig::backend`. With `Auto`, the environment variable
`SPOT_GRAPHICS_BACKEND` (`sdl_gpu` or `vulkan`) chooses, as the tests do to run on each; otherwise the device takes
Vulkan where it can and SDL_GPU everywhere else, falling back to SDL_GPU when Vulkan fails to start.

- **Vulkan through NVRHI** (`graphics/nvrhi/`), on Windows and Linux, the default where the GPU runs Vulkan 1.3:
  NVRHI tracks resource states and places barriers, and opens compute, bindless resources, indirect draws and GPU
  timers. The backend makes the Vulkan instance, device and swapchain NVRHI runs on (`nvrhi_vulkan.cpp`), on the best
  GPU that runs it, with Vulkan's validation layer in debug builds when it is installed. Devices without a window load
  the Vulkan loader themselves, so they run under any SDL video driver. CMake fetches NVRHI and Vulkan's headers, so
  building needs no SDK; running needs only the GPU's driver. Vulkan has no mipmap generation, so the backend draws
  each level from the one above (`mip_downsample.frag.hlsl`).
- **SDL_GPU** (`graphics/sdl_gpu/`), over Direct3D 12, Vulkan or Metal, on every platform: macOS, whose Metal NVRHI
  lacks, and machines without Vulkan 1.3.

NVRHI uniforms use volatile constant-buffer chunks for each frame in flight, shader stage and uniform slot.
Each chunk has a bounded version ring. When a frame exhausts it, further writes use another chunk, and later frames
reuse the chunks after the frame slot's GPU fence completes. Probe captures and crowded scenes can therefore exceed
8192 writes without overwriting uniforms referenced by earlier draws or exhausting a fixed per-slot buffer.

SDL 3.4.18's D3D12 descriptor heap reservation is patched at configure time by
`cmake/spot_sdl_descriptor_heaps.cmake`. A graphics draw reserves room for all its resource tables before binding
them, and rebinds its tables when a heap rotates. Large frames with probe captures can otherwise overrun a heap
mid-table. Review this patch when updating SDL.

#### The contract

What a backend must do is written down in two parts, and `tests/rhi_tests.cpp` checks both on every backend built
and supported on the machine, each on an offscreen device.

- **The baseline**, which every device does and code never checks for: shaders and pipelines from `ShaderDesc`,
  vertex, index, uniform and storage buffers, indexed and instanced draws, every blend mode, back-face culling, depth
  targets with every comparison and bias, viewports and scissors, color render targets of every uncompressed format
  but those `SupportsRenderTarget()` names, 2D and cube textures with their mip levels, 3D textures, generated
  mipmaps, 4x multisampled RGBA8 targets resolved into textures or the window, uploads at any time and texture
  readbacks. Its tests are tagged `[baseline]`.
- **The capabilities** (`GraphicsCapabilities`), which a device may lack: compressed textures, compute, indirect
  draws, several color targets, GPU timers and texture tables. A backend reports only what it does, and refuses the
  rest after logging why; each capability's test runs where the device reports it and warns where it does not.

The engine's renderers use only the baseline, or take a fallback when a capability is off, so every game runs on
every backend. `GraphicsConfig::baselineOnly` makes a device report no capability, whatever its GPU does: GPU
tests make every engine renderer on such a device, and golden-image tests render a scene with and without it to see
that the fallbacks look the same. A new backend implements `graphics_backend.h` and passes `rhi_tests.cpp`; a new capability gets a
field, a refusal where it is off and a test.

Renderer and golden-image tests run on each platform's default backend (`ctest --preset msvc-debug-gpu`). When a
backend or a shader changes, the whole GPU suite runs on each backend: `msvc-debug-gpu-sdl-gpu` and
`msvc-debug-gpu-vulkan` (and their Release and Ninja variants) set `SPOT_GRAPHICS_BACKEND` for it.

### Fullscreen passes

`FullscreenPass` (`engine/spot/render/fullscreen_pass.h`) runs a fragment shader over every pixel of a pass's target,
as post-processing effects do: one triangle covering the target, built from the vertex index, with texture
coordinates from (0, 0) at its top-left corner. The fragment shader takes `SV_Position` then `float2 uv :
TEXCOORD0`; `Draw()` binds its pipeline and the input textures, and uniforms pushed before stay set.

```cpp
auto tonemap = Spot::FullscreenPass::Create(device, Shaders::TonemapFrag, {.targetFormat = device.GetWindowFormat()});
auto pass = context.BeginRenderPass();
pass.PushFragmentUniforms(0, exposure);
const std::array inputs{Spot::FullscreenInput{hdr.get(), sampler.get()}};
tonemap->Draw(pass, inputs);
```

### Render graphs

`RenderGraph` (`engine/spot/graphics/render_graph.h`) describes a frame as passes that declare the textures they read
and write, then runs them in the order they were added. Passes create the textures that live for the frame only
(`RenderGraphBuilder::Create()`), and import the others, the frame target included (`Import(name, nullptr)`).
Before running, the graph leaves out passes whose results nothing uses (writing an imported texture, or
`KeepAlways()`, is what keeps a pass), and backs transient textures with textures it keeps from frame to frame:
textures of the same description that are not in use at the same time share one, so a frame of many effects needs
few targets, and none are created once sizes settle. Backends order the GPU's work on textures themselves, so the
graph has no barriers to place. Built on the public API alone, it is how a game composes passes of its own too.

```cpp
Spot::RenderGraph graph; // kept across frames, so its textures are
const auto target = graph.Import("Window", nullptr);
Spot::RenderGraphTexture scene;
graph.AddPass("Scene", [&](Spot::RenderGraphBuilder& pass) {
    scene = pass.Create("Scene", {.width = w, .height = h, .format = Spot::TextureFormat::Rgba16Float,
                                  .renderTarget = true});
    pass.Write(scene);
}, [&](Spot::RenderGraphResources& resources) { /* draw into resources.GetTexture(scene) */ });
graph.AddPass("Tonemap", [&](Spot::RenderGraphBuilder& pass) { pass.Read(scene); pass.Write(target); },
              [&](Spot::RenderGraphResources& resources) { /* draw into the window */ });
graph.Execute(device, context);
```

### Shaders

Shaders are HLSL files named `*.vert.hlsl` or `*.frag.hlsl`. `spot_add_shaders(<target> ...)`
(`cmake/spot_shaders.cmake`) compiles them to SPIR-V, MSL and, on Windows, DXIL, and generates a header per shader
with a ready-to-use `ShaderDesc` (the engine's are in `Spot::Detail::Shaders`), holding a second SPIR-V for the
Vulkan backend, whose textures, samplers and buffers are numbered as NVRHI binds them. Conventions follow SDL_GPU:
vertex uniforms at `register(b0, space1)`, fragment textures and samplers at `register(t0, space2)` and
`register(s0, space2)`, and vertex inputs as `TEXCOORD{N}` for attribute `N`.

Shaders `#include` headers from their own folder, from the engine's shader headers (`engine/spot/render/shaders/include/`)
and from the folders given as `INCLUDE_DIRECTORIES`; a change to any `.hlsl` file there compiles them again. The engine
builds the shader tools once, and its CMake package hands games `spot_add_shaders()` with them
(`cmake/spot_shader_function.cmake`), so a game compiles shaders of its own in its `CMakeLists.txt`, after
`spot_add_game()`:

```cmake
spot_add_shaders(game_code terrain.vert.hlsl terrain.frag.hlsl)
```

## Renderers

| Renderer | Draws |
|---|---|
| `Renderer2D` | Colored and textured quads and text, batched, in the order given, with alpha blending, inside a pass the caller opens; `SetTransform()` places what follows, as world text and sprites at a depth need |
| `Renderer3D` | Lit, textured, shadowed meshes and models with a sky; it opens the pass described to `Begin()` in `End()`, after drawing shadow maps |
| `LineRenderer` | One-pixel lines in 3D, depth-tested or over everything, inside a pass the caller opens; it draws the lines it is given, and `SceneRenderer` gives it the `DebugDraw` queue |
| `SceneRenderer` | Whole scenes as games show them, through their main camera (`engine/spot/scene/rendering/`) |

The renderers know nothing of scenes. `engine/spot/scene/rendering/scene_drawing.h` draws a scene's components with them:
`DrawScene(Renderer3D&, Scene&)` its `MeshRenderer`s, `SkinnedMeshRenderer`s, `Light`s and first `Sky` and `Fog`,
`DrawScene(Renderer2D&, Scene&)` its sprites and tilemaps, `DrawWorldText()` its `TextRenderer`s and
`DrawScene(ParticleRenderer&, Scene&)` its particle systems. It uses only the renderers' public API, so games that
keep their objects some other way draw them the same way.

### Inside Renderer3D

`renderer_3d.h` is small: the public API over an `Impl`, so the parts it draws with change without touching code that
uses it. The `Impl` (`renderer_3d.cpp`) selects the frame's lights, uploads them and runs `End()`; the parts share a
`Renderer3DState` (`renderer_3d_internal.h`), the frame being drawn and what every part binds:

- `MeshBatcher` (`renderer_3d_meshes.cpp`) culls the frame's meshes against the view, sorts them, gives them their
  looks, uploads their instances and draws them, in the view's pass and into the camera's depth.
- `ShadowRenderer` (`renderer_3d_shadows.cpp`) draws the directional light's cascades and the tiles of point and spot
  lights, culling the casters of each view.
- `SkyRenderer` (`renderer_3d_sky.cpp`) draws the sky, and its clouds over the opaque surfaces, and captures the
  light it gives surfaces.
- `WorldCuller` (`renderer_3d_worlds.cpp`) keeps render worlds on the GPU in batches and, where the device has compute
  and indirect draws, culls their instances there.
- `ProbeRenderer` (`renderer_3d_probes.cpp`) keeps the reflection probes' captures in an atlas and captures them.

`End()` draws a view through `DrawView()`: shadows, then the depth prepass, then the lit pass, which draws the sky,
the custom surfaces, the opaque and cutout meshes, the sky's clouds at their depth (see [The sky, clouds, stars and
the moon](sky.md)) and last the transparent meshes, which blend over them. With `Renderer3DConfig::volumetricClouds`, the
main view marches the clouds as a volume before that pass, against the camera's depth. A frame's main view
is drawn once; a probe's capture draws more views first, one per face of a cube around it, with the same meshes,
surfaces and lights, so everything that draws a view takes the view from the `Renderer3DState` rather than assuming
the main camera. `Renderer3D::Impl::Capture()` draws a probe never captured whole, so it lights the view at once, but
refreshes one face a frame, which spreads a refresh over six frames: six more views of the scene, each with its
shadows, are what made refreshing captures expensive. While `Renderer3DState::capturing` is set, the views draw one
shadow cascade into its tile of the main view's atlas, cleared alone rather than with the atlas, and sky occlusion only
as far as they see. They take point and spot light shadows from the tiles the last main view left
(`ShadowRenderer::ReuseLocalShadows()`), for the lights whose views are still the same, rather than drawing and
clearing the whole atlas, which the main view drawn after them would draw again: that halved a capture's GPU time in
Rabble's playground (about 1.9 to 1.0 ms a face at Ultra on a GTX 1660). A light that moved, or had no tile in the last
view, casts no shadow in that capture; before any main view, captures draw their own tiles.

### Models and submeshes

`ModelData` reads a glTF scene into nodes with names, local matrices, parents and mesh indices. Parents precede
their children; nodes without meshes remain in the hierarchy. Mesh vertices stay in mesh space, and nodes sharing
a glTF mesh share its buffers. Each triangle primitive becomes a `SubMesh` index range with its own material.
`MeshData::AppendSubmesh()` combines geometry into these ranges; meshes without explicit ranges have one range
covering every index.

`Model::GetNodes()` exposes the loaded hierarchy, and `GetNodeTransform()` gives a node's matrix in model space.
`GetParts()` exposes its drawable submeshes with their accumulated matrices. `Renderer3D::DrawModel()` multiplies
those matrices by the caller's transform. `DrawMesh()` can select a submesh, or draw the whole mesh with
`Mesh::AllSubmeshes` (the default). An invalid submesh is logged and skipped. Batching and shadow passes use the
same index ranges. Negative scales reverse culling and tangent handedness, so mirrored nodes retain their surfaces
and normal maps.

### Culling

`Renderer3D` draws only what can be seen. Each shadow pass leaves out the meshes outside its light's view, and
`End()` leaves out of the view's pass the meshes whose bounds are outside the camera's frustum, or under a pixel
across (`MinVisiblePixels`), which would cost their vertices in every pass of the view for a flicker; `GetStats()` and the
profiler count both (`visibleMeshes` and `culledMeshes`). A camera also sees only the layers in its `cullingMask`
(`Camera3D::cullingMask`, set on the `Camera` component, which the inspector shows as layers to tick):
`DrawScene(Renderer3D&, Scene&)` skips the meshes of entities on the others, in its shadows too.

### Depth prepass

The lit pass's fragment shader is by far the costliest part of a frame: every light of the pixel's cluster, their
shadows, the probes and the sky. Drawn in the order that batches best, the surfaces of a view cover each other several
times over, and each covered fragment was shaded before the nearer one replaced it. With
`Renderer3DConfig::depthPrepass` (`depthPrepass` in the rendering settings, on by default), the main view first draws
the depth of its opaque and cutout meshes into the view's depth target (`MeshBatcher::DrawDepthPrepass()`), applying the
target's depth clear, which the lit pass then leaves out. The lit pass draws those meshes with pipelines that keep
only the fragments at exactly that depth, without writing it, so only the nearest surface of each pixel is shaded,
once. Equal rather than less or equal matters for cutout meshes: the texels the prepass cut out of leaves in front of
the nearest surface are left out of its depth, so less or equal let them through to the fragment shader, which shaded
them before discarding them, together with whole warps they shared with lit pixels. Equal rejects them before they are
shaded (in Rabble's meadow at High, foliage of cards of leafy twigs, the lit pass went from 6.1-6.6 to 5.0-5.2 ms).

That needs both passes to reach the very same depth. The prepass draws with the lit pass's own vertex shaders
(`mesh.vert.hlsl`, `skinned_mesh.vert.hlsl`), whose positions are `precise`, so no compiler fuses their steps
differently in the two pipelines. Opaque meshes write depth alone; cutout ones drop their pixels in
`mesh_depth_cutout.frag.hlsl` as `mesh.frag.hlsl` does, at the same UVs, own or projected (`mesh_input.hlsl` holds what
both read). Repeated meshes share a draw through a list of command indices, as in the camera-depth pass; batches of GPU
worlds draw the instances their culling kept, and skinned meshes share a draw with their neighbors. The draws are
counted as `Depth prepass draw calls`, and the GPU's time as `Depth prepass`.

The sky lies on the far plane and is tested against the depth, so it is drawn only where nothing is in front of it.
It is drawn after the custom surfaces and opaque meshes, not before them, so pixels they cover never shade it: early
depth testing discards them, where a sky drawn first was worked out under the whole view (about a millisecond at
1080p on a GTX 1660, in a view mostly of terrain, which is not in the prepass).
Custom surfaces are not in the prepass, since their depth is optional and their own shaders may not match it to the
bit: they draw in the lit pass as before, tested against the meshes' depth, so meshes in front hide them before they
are shaded. Transparent meshes are tested against it too, as before, and the depth the lit pass leaves is the same as
without the prepass. A probe's capture, small and drawn once, leaves it out. Ambient occlusion keeps its own
single-sample camera depth, since it needs the custom surfaces and, under multisampling, a texture it can read. The
prepass goes before it, so with a single sample that depth is the prepass's copied (`depth_copy.frag.hlsl`) with only
the custom surfaces drawn over it (`MeshBatcher::RenderCameraDepthFromPrepass()`), rather than every mesh drawn again;
multisampled targets still draw it.

The prepass costs a pass over the vertices of what is in view, which surfaces covering each other repay, as in most 3D
views. In benchmark scenes (Release, Vulkan, GTX 1660, 1600x900 with 4x MSAA), it took the lit pass from 8.0 to 3.6 ms
of GPU time for 0.5 ms of its own, and the frame from 12.1 to 8.5 ms.

### Shadows

The first directional light that casts shadows draws them into cascades: slices of the view up to
`shadowDistance`, split more finely near the camera, each seen by the light through an orthographic view around the
smallest sphere holding its slice. The sphere keeps its size as the camera turns, and its view moves in whole texels,
so shadows do not shimmer as the camera moves; each cascade blends into the next over its last tenth, and the last
fades out. The main view's cascades from the third on, which hold most of the casters, take turns
(`FirstSharedCascade`): each is drawn around a sphere a tenth larger than its slice, and kept rather than drawn in the
next frame while the slice still fits in it and the light has turned less than a quarter of a degree, so each is at
most a frame old and only the tiles drawn are cleared; the profiler counts `Shadow cascades kept`. Casters whose
bounds are under a texel and a half across in a cascade, or in the sky's occlusion, are left
out of it (`MinCasterTexels`): their filtered shadows would hardly show, and far cascades hold many small things.
Shadow pipelines clamp depth rather than clip it, so what lies between the light and a cascade's slice,
such as a roof above the camera, still casts its shadow. Point and spot lights draw theirs into tiles of a shared
atlas, six per point light. Each pass draws only the casters its view sees. Surfaces look shadows up through 16
comparisons on a small Poisson disk, each blending four texels, so edges fade over about four texels, the same way at
every pixel, so they do not flicker. The four outermost go first: where they agree, as they do wherever a surface is
wholly lit or wholly in shadow, the other twelve are left out, so only the edges between take all sixteen. The sky's
occlusion is looked up the same way.

A directional light whose source has a size (`LightData::angularRadius`, which a `Sky` gives its sun and moon from
their discs) softens its cascades' shadows as the sun's are, sharp where a caster touches what it shades and blurred
farther from it (percentage-closer soft shadows, `GetPenumbraTexels()` in `surface_lighting.hlsl`): 16 texels of the
cascade around the point, as far as the widest penumbra reaches, find the casters nearer the light (the four
outermost first, and the other twelve only where those disagree, as in the filter), and their average distance from
the point, times the tangent of the light's angular radius, is how wide the disc of comparisons is, from
the usual 1.5 texels up to 12. Each comparison stays inside the cascade's tile. Lights without a size, and point and
spot lights, keep the narrow disc. The tangent travels in the light's `cone.x`, which directional lights have no use
for.

A point or spot light's tiles keep what they hold from one frame to the next while the tile's view and what it sees of
the casters are the same: their meshes, transforms, alpha masks and poses, which each view sums up as it gathers them
(`ShadowLook`, added up so the camera's order of the casters does not matter). Lights keep the tiles they had where
those are still free, so a lamp that stands still keeps its shadows however the camera moves, and a point light's six
faces go through only the casters within its reach, gathered once. Tiles drawn again among kept ones are cleared one by
one with a triangle the viewport's depth range puts at the far plane; with none kept, the whole atlas is cleared at
once. Custom surfaces draw shadows whose changes Renderer3D can tell only from `CustomSurface::GetShadowRevision()`,
which they change whenever what they cast would: with every surface of the frame giving one, tiles are kept while the
revisions are the same; with any surface giving none, the default, every tile is drawn.
The profiler counts `Shadow tiles kept`. In scenes with static lamps, their tiles are all kept
while nothing moves, taking shadows down significantly in both CPU and GPU time.

### Clustered lights

Up to `Renderer3D::MaxLights` (256) lights light each frame, ambient ones aside, without each pixel going through all
of them. The view is cut into clusters, 16 by 9 tiles of the screen by 24 slices of depth, even in the logarithm of
depth so near slices are thin; each frame the CPU lists, for each cluster, the point and spot lights whose spheres
may reach it (`Detail::BuildLightClusters()`), and the lights and lists go to the GPU in storage buffers. Each pixel
finds its cluster from its position and depth and goes through the directional lights, which reach everything, and
its cluster's lights, in two loops that each know the kind of light they go through, so neither carries the other's
falloff and shadows, which keeps the shader small enough for the GPU to run more pixels at once. Clusters hold every
light that may reach them, so a pixel beyond a light's range stops there, before its highlight. Shadows keep their own
budget: the first directional light's cascades, and `Renderer3D::MaxShadowTiles` tiles for point and spot lights,
given to those nearest the camera.

### Light from all around

Besides its lights, a surface gets light from all around: what bounces off everything else, which lights the sides
facing away from the lights. `LightSurface()` (`surface_lighting.hlsl`) adds it up from three places, each scattered
by an irradiance along the normal (nine spherical harmonics) and reflected from a blurred capture along the mirror
direction, the blur picked by the roughness (split-sum image-based lighting):

- **Ambient lights**, the same from every direction, which the game places by hand.
- **Reflection probes** (`Renderer3D::DrawReflectionProbe()`, `ReflectionProbeData`): the scene captured around a
  point, which lights what is inside the probe's box in place of the sky. That is the light that bounces off the
  walls of a room or a cave, where the sky does not reach. `ProbeRenderer` captures a probe the first time it is
  drawn, and again a face a frame when it moves or its `version` changes, one probe at a time, the nearest the camera
  first: six
  views of 128 pixels around it, through `DrawView()` with what the frame draws, lit by everything but probes, so a
  capture holds the light that reaches the probe from outside it. Each face is drawn by a camera, whose axes are
  right-handed, and copied mirrored into a cube map, whose faces are not; the cube is blurred for five roughnesses
  into the probe's tile of an atlas (`MaxReflectionProbes`, 16, tiles, octahedral, each level under the one before,
  with a border of a texel so filtering stays inside), and its irradiance projected into a row of nine harmonics,
  as the sky's is. Surfaces go through the frame's probes from the smallest box, each taking the share of the light
  that the probes before left, faded in over `blendDistance` from the box's faces; reflections are turned toward
  where they meet the box (box projection), so they line up with the walls they reflect. The sky lights what the
  probes leave.
- **The irradiance volume** (`Renderer3D::DrawIrradianceVolume()`, `IrradianceVolumeData`, one a frame): a grid of
  probes across a box, up to `MaxIrradianceProbes` (1024), which takes over the sky's diffuse light for what the
  reflection probes leave, faded in over `blendDistance`; the sky's reflections stay. `ProbeRenderer` captures
  `Renderer3DConfig::irradianceProbesPerFrame` probes never captured a frame, then refreshes one face a frame, never
  in a frame that captures a reflection probe: those of an older `version`, then, with `refresh`, the one captured
  longest ago. Each
  probe is six 32-pixel views through `DrawView()`, which see four cell diagonals far, the sky standing in past that,
  so they draw the meshes around the probe rather than the whole world, as reflection probes are, but lit by the volume too, so light bounces once more each
  round of captures. Each face is copied into a small cube whose first four harmonics are projected into the probe's
  row of the probes' irradiance texture, after the reflection probes' rows, so it needs no texture slot of its own.
  A single-sample depth of the face (`MeshBatcher::RenderCameraDepth()` into the volume's own target) gives the mean
  and mean squared distance the probe sees across it (`volume_distance.frag.hlsl`), clamped to a cell and a half,
  in six more texels of the row; alpha 1 marks a captured probe, and a changed volume clears its rows to 0.
  `GetVolumeIrradiance()` blends the eight probes around a point moved off its surface toward the normal and viewer,
  weighed trilinearly, by how much each faces the surface, and by Chebyshev visibility against the distances the
  probe saw along the faces the point lies toward (as DDGI does with octahedral depth), dropping weights under
  0.001 and probes not captured. It evaluates first-order harmonics only. Probes inside geometry see through its
  culled back faces and leak, and the per-face distances are coarse, so walls thinner than a probe cell can still
  leak at their edges; place probes off walls and keep rooms in reflection probes, which take precedence.
- **The sky**, captured as the `Sky` component describes below, as much as the point is in the open: the **sky's
  occlusion** (`Renderer3DConfig::skyOcclusionSize`) is the depth of the highest casters around the camera, seen
  from straight above through `ShadowRenderer` like one more shadow view, which moves in whole texels. The main view
  draws it again every few frames (`SkyOcclusionInterval`), or at once when the camera has moved an eighth of its
  reach, and probe captures well inside it read it rather than draw their own: what moves under cover shows a few
  frames late, for most of the map's cost (up to 1.4 ms at Ultra in Rabble's playground on a GTX 1660).
  `GetSkyVisibility()` counts the share of a disc around the point where nothing is higher
  than it, at its four outermost points and, where they disagree, four more nearer its middle. Its radius grows to twice the height of the overhead cover, with a minimum of a couple of meters,
  so narrow elevated canopies leave the surrounding hemisphere open: a floor under a roof or in a cave sees none of the sky, the ground under a tree some. The disc moves off
  the surface the way it faces along the ground, so walls look into the air in front of them, and a sloping surface
  only counts what rises above its own slope, so hillsides do not hide themselves. It reaches
  `skyOcclusionDistance` around the camera, past which everything is in the open. What covers a point is not black:
  in place of the sky it hides, the point gets the sky's **bounce** (`SkyLighting::bounce`, `skyBounce` in the
  shaders), the light of the ground reflected again by the cover's underside, scaled by the ground's color. This approximates the unresolved interreflection without applying the ground's
  absorption twice.

**Ambient occlusion** (`Renderer3DConfig::ambientOcclusion`, `AmbientOcclusion`) darkens all three in creases,
corners and where things touch, on top of the materials' occlusion maps. Before the lit pass, `End()` draws the
camera's depth (`MeshBatcher::RenderCameraDepth()`, which `RenderCameraDepth()` then gives as it is) and
`AmbientOcclusion` integrates cosine-weighted horizons in view-space slices (GTAO), with squared radial steps on
both sides. Depth neighbors closest to the receiving plane reconstruct geometric normals. Each slice is normalized
by its open horizon so finite angular sampling does not darken tilted planes. World-space radius falloff, a receiving
plane bias and an assumed occluder thickness restrain silhouette halos. A full-resolution RGBA8 target holds AO in
red, an octahedral view normal in green/blue and contact visibility in alpha. Two separable reconstruction passes
weight neighbors by normal agreement and symmetric receiving-plane distance, preserving foreground edges.
`AmbientOcclusionSettings` clamps sampling to four slices/eight steps per side; maximum quality selects both limits.
With `halfResolution`, the occlusion pass and its reconstruction work on every other pixel along each axis, reading
the full depth at the pixel each texel stands for, and `ambient_occlusion_upsample.frag.hlsl` brings the result to the
depth's size, weighing the four nearest texels bilinearly and by how near their depths are to the pixel's, so it does
not bleed across silhouettes; where none is near, the nearest stands. Surfaces read it as before. It costs about a
quarter as much (Rabble turns it on for every preset); thin things' contact shadows soften a little.
Opaque surfaces read it by pixel (`GetScreenOcclusion()`, which `ShadeOpaqueSurface()` multiplies their
occlusion by); transparent ones, which the depth does not hold, do not. Light bounces between the surfaces of a crease
before it leaves, which occlusion alone leaves out, so the light surfaces scatter is darkened less the brighter they
are (`GetDiffuseOcclusion()`, Jimenez et al. 2016): a white crease stays light, a dark one goes dark. Occlusion also hides more of the reflections
of smooth surfaces and at grazing angles (`GetReflectionOcclusion()`). Only what the camera's depth holds hides
anything, so custom surfaces take part through `CustomSurface::DrawDepth()`, as they cover the sky through
`DrawShadow()`.

Contact shadows march short view-space rays toward the directional light selected for cascaded shadows, using
the same depth and output. Independent length, depth-thickness and step controls bound the cost (12 steps by
default, maximum 16). Receiving-plane rejection prevents flat-surface self-shadowing; ray ends and screen borders
fade. Only that light's direct diffuse/specular/clearcoat lobes read alpha (`GetScreenContactShadow`), never ambient
illumination or other lights. Transparent materials omit it, and custom opaque shaders can use the shared helper.
Probe views and disabled AO bind white. Screen-space depth still cannot represent hidden/back-face geometry.

The gray-card lighting regression measures a neutral 0.18-albedo surface under the default clear sky, with AO,
sky occlusion and directional shadows. Linear 8-bit luminance on the GTX 1660 is approximately 46.1 in the open,
13.9 under a canopy, 2.0 in a closed room with a reflection probe and 25.0 with the room's point light on.
It checks relative contrast below clipping. The crease regression checks contact occlusion separately.

### Instancing

`Renderer3D` draws meshes that look the same together. It sorts small keys, then moves each command once. It sorts the frame's opaque meshes by pipeline, then material,
then mesh, then from the nearest to the farthest, so state changes as rarely as it can (`GetStats()` counts
`pipelineChanges` and `materialChanges`) and what is in front hides what is behind before it is shaded; meshes with the
same mesh, material values and pipeline thus sit side by side. It then puts every mesh's transforms in one storage
buffer, and draws each run of them in view as instances of one draw, in the view's pass and in each shadow pass. Nothing
needs to be marked: a level of the same crates is a handful of draws (`GetStats().drawCalls` counts draws, not meshes).
Materials batch by their values, so copies of a material batch as well as the same asset.

### Render worlds

A `RenderWorld` (`engine/spot/render/render_world.h`) holds what stays from frame to frame: meshes are added once
(`AddMesh()`, which returns a `RenderObjectId`), changed only when they change (`SetTransform()`, `UpdateMesh()`) and
removed, and `Renderer3D::DrawWorld()` draws every one on a layer the camera sees. Each object keeps its world bounds,
index range and whether its transform mirrors, worked out when it changes rather than each frame; materials are read
when drawn, so edits to them show at once. Objects are kept side by side and ids stay safe after removal, so a game
keeping its objects elsewhere, such as in an ECS, fills one the same way. Skinned meshes, whose poses change every
frame, are still handed over each frame with `DrawSkinnedMesh()`.

With `Renderer3DConfig::gpuCulling` (`SceneRendererConfig::gpuCulling`, or `gpuCulling` in the game's rendering
settings), off by default, renderers keep each world they draw on the GPU: its instances in a buffer of their own, in
batches of up to 128 objects drawn the same way (same layer, material, mesh and range, mirroring and shadows) and near
each other, along a Morton curve through the world. A frame then costs the CPU a command per batch, not per object:
views leave out the batches they cannot see, and the GPU culls the instances of the others. Where compute shaders and
indirect draws are available, a compute pass (`world_cull.comp.hlsl`) runs a group per batch that keeps the instances in
view, of the level of detail their screen size picks, and not hidden behind what the last frame of the same view drew,
writes them side by side in their order, so the image does not change from frame to frame, and writes the batch's
indirect draw, which the view's pass then draws: instances culled cost the GPU nothing. Hidden means behind the farthest
depth of every 16-pixel tile the instance covers in the last frame's depth (`hiz_reduce.frag.hlsl`), as that frame's
view saw it; an object a frame reveals shows from the next. Elsewhere the mesh shaders cull the instances themselves
(`Instance::bounds` and the frame's `cullPlanes`), drawing those outside as nothing. Shadow views cull the instances of
the batches they reach on the CPU into their casters, since small views, such as a point light's faces, see few of them.
Only what changed goes up again, in runs of neighbors, as the world's change stamps tell; adding, removing or restyling
objects rebuilds the batches. Transparent materials are drawn object by object, sorted, as `DrawMesh()` does, and a
renderer lets go of worlds it has not drawn for 120 frames. A batch the CPU keeps counts whole in `visibleMeshes`.
Without it, a world's objects are drawn one by one, as `DrawMesh()` draws, culled and given their level of detail on the
CPU: simpler and as fast for the few hundred objects most scenes hold, while GPU culling spares the CPU a command per
object in scenes of thousands.

Objects of a world can have levels of detail (`RenderMeshDesc::lods`, `MeshRenderer::SetLods()`): up to three
simpler meshes, each shown once the object's screen size (`GetScreenSize()`: the height of its bounds as a fraction
of the view's) is below its own `screenSize`, and `cullScreenSize`, below which nothing is drawn. Each level is an
instance of its own, batched with the others of its mesh, and the shaders draw the one whose range the size falls in,
as the view's camera sees it, in shadows too, so they fall from the same mesh. Levels draw their whole mesh, and are
chosen by the bounds of the object's own.

Games that keep many copies of a few meshes themselves, as `TerrainFoliage` keeps its plants (see
[Terrain](terrain.md#foliage-terrainfoliage)), draw them with `Renderer3D::DrawMeshInstances()`: a buffer of
`MeshInstance`s (`engine/spot/render/mesh_instance.h`), which is the mesh shaders' own `Instance`, a range of them, the
same instances on the CPU and bounds around them all. It makes the very command a batch of a world kept on the GPU
makes, without a culling pass: the mesh shaders leave out the instances outside the view and outside their range of
screen sizes, which `MeshInstance::Make()` puts where world instances keep it, so a level of detail is a run of
instances of its mesh, and shadow views cull them on the CPU, as they cull world batches. `GetViewProjection()` gives
what draws them the camera's view, to leave out early the batches it cannot see.

Instances can sway in the wind, as plants do. `MeshInstance::Make()` puts how far one sways in the second element of
its skin, which only skinned meshes use otherwise and those have shaders of their own, and `DrawWind()` gives the frame
its wind, which the frame uniforms carry to `mesh.vert.hlsl` and `shadow.vert.hlsl` alike: `GetWindSway()`
(`include/wind.hlsl`) bends each point along the wind by the square of its height over the mesh's origin, in gusts
rolling along it from where the instance stands, and a little across it, so the foot stays put and shadows sway with
what casts them. Everything else has a sway of 0 and is drawn as it was; the depth prepass and the view's pass bend
alike, so their depths still match.

The camera-depth pass batches repeated meshes too, through its list of command indices. Opaque instances can share
a depth draw across different colors and PBR materials; cutout instances also require matching alpha textures,
alpha values, cutoffs and filtering. It keeps pipeline, mesh and alpha bindings between draws, and the profiler's
`Camera depth draw calls` counter records its mesh draws. Main-view GPU culling runs before ambient occlusion, so
camera depth and color reuse the same compact visible-instance lists and indirect arguments instead of processing
rejected instances again in the depth vertex shader. Shadow views keep their own caster lists.

The mesh fragment shader checks the base-color alpha before reading the normal map or evaluating its tangent
frame. UV gradients are taken before clipping and passed to the normal-map sample explicitly, preserving mip
selection at cutout edges while avoiding that work for the empty parts of foliage cards.

Scenes keep theirs in a `RenderWorldSystem` (`engine/spot/scene/rendering/render_world_system.h`), which `DrawScene()`
creates and syncs: it visits the scene's `MeshRenderer`s, and takes from each only what changed since the last sync,
as `Transform::GetVersion()` (which changes when the transform or an ancestor moves) and the renderer's own changes
tell, then removes the objects of renderers that went away or were disabled. That full visit only happens when what
the scene holds changed (`Scene::GetStructureVersion()`); otherwise it visits only the entities the scene recorded as
moved or changed (`Scene::TakeChangedEntities()`, fed by transforms and `Component::MarkChanged()`), so a large world
that mostly stands still costs next to nothing. Graphics never sees the scene.

### Custom surfaces

A game whose geometry is kept in buffers of its own, such as terrain, draws it with its own shaders inside
`Renderer3D`'s passes, so it looks like the rest: a `CustomSurface` (`engine/spot/render/custom_surface.h`) handed to
`Renderer3D::DrawSurface()` each frame, or kept by a `SurfaceRenderer` component, which `DrawScene()` draws on the
layers the camera sees. Renderer3D calls it back in each of its passes with a `SurfaceDrawContext`: the pass, the
view and its frustum planes for culling, and what pipelines must match there.

- **Lit**: in the view's pass, before the meshes, whose depth the depth prepass has drawn already (see
  [Depth prepass](#depth-prepass)), and the sky, which shows only where nothing wrote depth, so a blended surface
  needs something opaque behind it; with the view and the frame's lighting already bound, so a surface binds only its
  pipeline, buffers, textures and uniforms of its own. Its vertex shader reads the view from `surface_frame.hlsl`;
  its fragment shader includes `surface_lighting.hlsl`, which declares every resource
  of the pass at the registers Renderer3D binds and shades a point as the meshes are (`ShadeOpaqueSurface()`, which
  also takes the geometric normal when a normal map tilts the one shaded, or `LightSurface()` and
  `GetReflectionOcclusion()` for shading of its own). Five texture slots and the fragment uniforms at `b1` are the
  surface's own; `mesh.frag.hlsl` is itself built this way. A surface drawn into the faces of a reflection probe's
  capture gets a `viewIndex` and a pass for each, like any view.
- **Over the scene**: surfaces whose `DrawsOverScene()` is true have their `DrawLit()` called in a pass of their own, the
  main view's only, after the opaque meshes, the sky, the clouds and the transparent meshes (see [Water](water.md), which
  is one). Renderer3D copies what the first pass resolved into a texture with mip levels (`Detail::SceneCopier`), makes
  the opaque depth available as a single-sample texture (the camera depth, drawn only if ambient occlusion and the clouds
  did not draw it), and opens a pass over the same targets, keeping their samples when multisampled; the surface gets them
  as `SurfaceDrawContext::sceneColor` and `sceneDepth`, and its depth hides what is drawn after it. `HasDrawsOverScene()`
  tells whether the view has anything, so nothing is copied for a view without water. A target that is the window, or
  multisampled without `keepSamples`, leaves them out with a warning.
- **Shadow**: each view of a shadow-casting light, depth only, with the depth clamp and bias of Renderer3D's own
  casters (`GetShadowDepthState()`).
- **Depth**: the camera's depth, when `RenderCameraDepth()` draws it for effects that read it, and for ambient
  occlusion before the view's pass.

Before opening a pass, Renderer3D calls `CustomSurface::Prepare()` with a `SurfacePrepareContext`: the render
context, the view's kind, matrix and frustum planes, and its `viewIndex`. A surface can dispatch compute here to
cull its geometry into indirect draw arguments. All the views of a shadow atlas are prepared before the atlas's
pass opens, so each needs separate output until its draw callback. `SurfaceDrawContext::viewIndex` identifies the
matching preparation; it starts over at `Begin()` and keeps advancing through subsequent `RenderCameraDepth()`
calls, and `mainView` is true for the camera's own lit view, which the surfaces that draw over the scene prepare for.
Preparation is optional; surfaces with CPU culling only implement their draw callbacks.

Drawn in the view's pass, surfaces also hide what is behind them from the occlusion culling of render worlds. Their
draws are their own: Renderer3D's statistics do not count them.

### SceneRenderer

`SceneRenderer::Render(context, scene, target)` draws one scene into the window or a texture. It draws meshes
through the first main camera (`FindMainCamera()`), then the shapes queued with `DebugDraw` (see
[Diagnostics](diagnostics.md)), then sprites and particles, all as light into an HDR image (`Rgba16Float`,
multisampled where the GPU allows). A tonemapper turns it into the target's colors, and the scene's interfaces
go over it (`UiSystem::DrawUi()`, which calls each active component's `OnDrawUi()` in pixels from the view's
bottom-left corner). An application's `RenderModule` (`scene/rendering/render_module.h`) draws its active scene this way
unless `RenderModuleConfig::drawScene` is off; the editor's game view uses the same renderer. Each frame is a render graph (see
[Render graphs](#render-graphs)): scene, sprites, particles, post-processing (temporal antialiasing first, when on), FXAA
and interface passes, whose HDR, depth and tonemapped targets the graph keeps at the frame's size.

### Render hooks

Games and systems draw passes of their own at fixed points of a frame (`RenderStage`): `BeforeOpaque` (into the cleared
HDR image; a sky draws over what it leaves at the far plane's depth), `AfterOpaque` (with the surfaces' depth; where
`DebugDraw`'s shapes are drawn), `AfterTransparent`, `BeforePostProcessing`, `AfterPostProcessing` (into the target, in
its colors, before the interfaces) and `Overlay` (over everything). A hook gets a `RenderStageContext`: the camera and
view-projection, a `RenderPassDesc` into the stage's targets that keeps what they hold (depth included before
post-processing), the format and sample count its pipelines must match, the depth target, and the HDR image so far.

```cpp
void OnEnable() override {
    m_hook = GetScene().GetOrAddSystem<Spot::RenderHookSystem>().AddRenderHook(Spot::RenderStage::AfterOpaque, [this](const Spot::RenderStageContext& stage) {
        auto pass = stage.context.BeginRenderPass(stage.pass);
        // ... draw with pipelines made for stage.colorFormat and stage.sampleCount ...
    });
}
void OnDisable() override { GetScene().GetOrAddSystem<Spot::RenderHookSystem>().RemoveRenderHook(m_hook); }
```

`RenderHookSystem::AddRenderHook()` hooks run wherever the scene is drawn, the editor's views included; `SceneRenderer::AddHook()`
hooks run first, for every scene that renderer draws. A hook that throws is logged and removed.

### Render scale

`SceneRendererConfig::renderScale` (`renderScale` in the rendering settings, from 0.25 to 1) draws the scene, from
its depth and HDR image through temporal antialiasing, bloom and exposure, at that share of the target's width and
height; the tonemapper then brings it to the target's size, filtering the image (`Tonemapper::Draw()`'s `filtered`),
and FXAA and interfaces are drawn at the target's size. Render hooks before post-processing see the scene's size in
`RenderStageContext::viewSize`, those after it the target's. Every pass over the scene's pixels costs about the square
of the scale as much, which makes it the setting that scales furthest on slower GPUs. Pixel-perfect cameras keep a
scale of 1.

### HDR and tonemapping

Light in a scene is not limited to what a display shows: a lamp, the sun or a glowing surface can be many times
brighter than white. `Tonemapper` brings an HDR image within the display's range with `TonemapSettings`: an operator
(`AgX`, the default, with a gentler shadow toe and bright saturated light turning toward white;
`Aces`, contrasty with saturated colors;
or `Linear`, which clips, for views that must show colors as they are), an exposure that multiplies the light first,
and dithering that hides banding. `SceneRendererConfig::tonemapping` and `SceneRenderer::SetTonemapping()` choose
them. `GetSkyExposure()` (`sky_data.h`) is the exposure a camera would choose under a sky, from what open ground
receives of the sun or the moon and of the sky, against the sunlight above the air: about 1 under a high sun, and
more as the light dims, though only by its 0.75th power and at most 16 times, so dusk stays dimmer than the day and
night darker still. It is the fallback on devices without compute. `Renderer3DConfig::hdr` makes Renderer3D draw
the sky's light as it is, for the tonemapper, rather than mapping it itself into displayable targets.

`AutoExposure` meters the HDR image on the GPU before bloom and UI. A clear pass, a bounded sampling pass (at most
256x144 samples), and one reduction pass build a 256-bin log-luminance histogram, trim configurable low/high
percentiles and expose the retained geometric mean toward 0.18. Black pixels are excluded and center weighting is
optional. GPU ping-pong textures hold the exposure, measured luminance, target and validity; completely black
frames preserve exposure, and the first valid frame snaps to target. No readback is needed.

Adaptation is exponential in log-exposure with separate light/dark rates, bounded exposure multipliers and an
unscaled frame duration. `SetView()` detects changed cameras, teleports, large turns and lens cuts; `Reset()` handles
explicit cuts. `SceneRenderer::ResetExposure()` exposes that reset to games. Scene rendering enables metering by
default and uses the active `PostProcessing` component's controls when present. Orthographic views meter only with
an explicit `PostProcessing` component; pixel-perfect views keep fixed exposure. Manual exposure and display
brightness remain compensation after metering. Editor viewports own separate
histories in `ViewportTargets`, even when they share a renderer. Devices without compute keep sky-based exposure.
The histogram/percentile approach is also described in [Epic's exposure documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/auto-exposure-eye-adaptation?application_version=4.27).

### Bloom

`Bloom` spreads light brighter than the display shows, as a lens does: it halves the bright parts of the HDR image
again and again (a 13-tap filter that keeps small bright details from flickering), then spreads them back up, each
level blending a wider glow over the one above it. `BloomSettings` has the threshold below which light does not glow
(fading in over half of it), the scatter, from a tight glow to one over the whole image, and the intensity the
tonemapper adds the glow with; an intensity of 0 turns it off. With `conserveEnergy`, all light glows, with no
threshold, and the tonemapper mixes the glow in at the intensity rather than adding it, so it moves light around
without adding any, as a lens does: the brighter a light, the brighter and wider its halo, so the sun's disc, drawn as
bright as the real one for its size, gets a soft halo that fades gradually, and a lamp a faint one. A few hundredths
look like a camera's lens. `SceneRendererConfig::bloom`, `SceneRenderer::SetBloom()` and `ViewportOptions::bloom`
choose them.

### Grading

`GradingSettings` changes the image's colors in the tonemapper's pass: on light, before the curve, a white balance
(`temperature` from cooler to warmer, `tint` from greener to more magenta, keeping the brightness), `contrast` around
middle grey in stops, and `saturation`; on the displayed colors, after it, a `vignette` that darkens the corners from
`vignetteStart`, and a LUT. LUTs are color cubes laid out as strips of their blue slices (`size * size` by `size`
pixels, such as 256 by 16) that map displayed (sRGB) colors: grade `MakeNeutralLut()` in an image editor and load it
as an `Rgba8` texture, which keeps its values as they are. `SceneRendererConfig::grading`,
`SceneRenderer::SetGrading()` and `ViewportOptions::grading` choose them.

### The look and the rendering settings

`RenderingSettings::MaximumQuality()` defines the highest built-in quality tier, with 8x MSAA, four 4096-pixel
shadow cascades over 120 meters, 1024-pixel local shadows and 1024-pixel sky occlusion over 128 meters. AO at its
maximum slices and steps, contact shadows, temporal antialiasing, screen-space reflections at their maximum steps and
volumetric clouds are enabled. Devices negotiate supported MSAA sample counts when targets are created.

The look of a game comes from the first active `PostProcessing` component in the scene: its tonemapper and exposure,
bloom and grading, LUT included (a texture asset imported with `srgb` off in its import settings, so its values are read
as they are). Without one, the rendering settings section of the project (`RenderingSettings`, "rendering") gives the
defaults, along with the quality the application draws at: FXAA, MSAA samples, the depth prepass, the sizes and distance
of shadows, ambient occlusion and the sky's occlusion, both on for games and off by default in `Renderer3DConfig`. The
editor's views use the same, and the Project Settings panel and the inspector edit both.

### Antialiasing

The common PBR surface shader filters GGX roughness using screen-space normal variance, including mapped normals.
The filter widens subpixel highlights in both direct lighting and IBL, with a bounded kernel, while constant normals
keep the authored roughness. Meshes compute the variance before alpha clipping and use it for opaque, cutout and
transparent shading. `specular_filter.hlsl` exposes the same filter to custom shaders. This follows the variance
filtering approach described in [Filament's material documentation](https://google.github.io/filament/Materials.md.html).

For ORM textures imported with `roughnessNormalImage`, `Texture::HasNormalVariance()` marks mip alpha as the square
root of unresolved normal variance. Mesh shading adds its square to the microfacet kernel, scaled by normal-map
strength squared, before the shared roughness clamp. This preserves unresolved detail after the sampled normal
becomes smooth. The variance is independent of the material's roughness multiplier and vanishes when normal
mapping is disabled. Custom surfaces can pass the same term to `ShadeOpaqueSurface`; older overloads remain valid.

Multisampling smooths the edges of what is drawn into the HDR image, where the GPU allows. `Fxaa` smooths what it
does not reach, such as thin highlights and the edges inside textures, after tonemapping, for little cost and a
slightly softer image: `SceneRendererConfig::fxaa`, `SceneRenderer::SetFxaaEnabled()` and `ViewportOptions::fxaa`
turn it on, next to multisampling or instead of it. The interfaces are drawn after it, so text stays sharp.

`TemporalAntialiasing` (`SceneRendererConfig::temporalAntialiasing`, off by default, on at maximum quality) resolves
what neither reaches: specular shimmer, alpha-tested foliage and the noise of screen-space effects. `BeginFrame()` gives
the camera `Camera3D::jitter`, an offset of a fraction of a pixel from an eight-sample Halton (2, 3) sequence, which
`GetProjection()` applies over any projection override; `GetUnjitteredProjection()` leaves it out. Everything drawn into
the HDR image goes through the jittered camera, render hooks included, so depth and color agree; reflection probe faces
and planar mirrors clear it. Shadow cascades are fit from the field of view, not the projection, so they do not shimmer.

The resolve runs before metering, bloom and tonemapping, on the resolved single-sample HDR image and single-sample
camera depth: the depth target itself without multisampling, `Renderer3D::RenderCameraDepth()` with it (drawn already
when ambient occlusion is on). Motion comes from reprojecting each pixel's depth through camera-relative matrices into
the previous unjittered camera; it is taken from the nearest depth in the 3x3 neighborhood, so the edges of what is in
front move with it. History is sampled with five-tap Catmull-Rom and clipped toward the variance box of the current
neighborhood in YCoCg, in a range compressed by `1 / (1 + max(rgb))` that keeps bright pixels from flickering. The
history's alpha holds each pixel's view depth: where the expected previous depth disagrees with the closest of the four
reprojected texels by more than 1% plus the pixel's own depth slope, the pixel is a disocclusion or something that moved
on its own, and takes the current frame. This is what keeps a car followed by a chase camera from smearing, since there
are no per-object motion vectors yet; parallel motion over a surface at the same depth falls to variance clipping.
Fast motion takes more of the current frame. A second pass applies contrast-adaptive sharpening (`sharpness`), or
copies at 0, into a separate texture so it never feeds back, restoring the scene's alpha over history's depth.
History resets for a different camera identity, a changed projection or size, or `SceneRenderer::ResetTemporalHistory()`.
Transparent surfaces are not in the depth and reproject with what is behind them, which clipping bounds. Pixel-perfect
views and the editor's scene views (`ViewportRenderer`) do not use it.

### Screen-space reflections

`ScreenReflectionSettings` (`Renderer3DConfig::screenReflections`) reflect the previous frame on smooth surfaces in the
forward pass: `LightSurface()` traces the mirror direction of each surface smoother than `maxRoughness` through `PreviousFrameData`, given with `Renderer3D::DrawPreviousFrame()`. That is temporal
antialiasing's history, whose alpha already holds view depth, so tracing needs no depth binding or copy, and its
camera; `SceneRenderer` passes it when both are on, which is why they need temporal antialiasing. The ray is clipped to
the previous camera's near side and marched at even steps across the previous screen, its depth interpolated through
`depth / w` and `1 / w`, which holds for orthographic views too. A step behind the stored depth by less than `thickness`
(scaled past 10 units, where depth is coarser) is refined by four bisections and read with linear filtering. Confidence
fades near the screen's edges, toward the ray's end and toward `maxRoughness`; where it is low, the probes' and the sky's
reflections remain, so what is off screen, hidden or out of reach falls back to them. One ray serves the base layer and
the clear coat, traced for the smoother. The mirror direction turns by the roughness and a per-frame noise, which
temporal antialiasing averages into glossy reflections. The previous frame is in HDR before exposure, as the current
lighting is, and includes last frame's reflections, which gives further bounces over frames.

The previous image is bound at `t14`; the four storage buffers follow at `t15` to `t18`, since sampled textures come
first in every backend's layout. Probe faces, mirrors and views without it bind white and skip the trace. Moving
objects are reflected one frame late and things hidden in the previous frame are missing, which the fallback covers.

## Scene components

- `Camera`: where a scene is seen from, looking down its entity's -Z; perspective or orthographic, with a
  background color.
- `SurfaceRenderer`: a custom surface made by code (see [Custom surfaces](#custom-surfaces)), which scenes save
  without it.
- `MeshRenderer`: a mesh with a material at its entity's world transform, with optional levels of detail
  (`lods`, `cullScreenSize`; see [Render worlds](#render-worlds)). Materials (`Material`) are
  metallic-roughness PBR, as glTF defines it, so models look as their authors made them: a base color, `metallic`
  (0 for dielectrics, 1 for metals) and `roughness` (0 for a mirror, 1, the default, for a matte surface), each with
  an optional texture that multiplies it (roughness in green and metallic in blue of one texture, as glTF packs
  them); a tangent-space normal map with its `normalScale`; an occlusion map, which darkens ambient light by
  `occlusionStrength`; and an `emissive` color and texture the surface gives off itself, which glow through bloom
  above 1. Dielectrics scatter their color and reflect about 4% of the light untinted; metals scatter nothing and
  reflect in their color. Highlights are GGX microfacets, as wide as the roughness says, with the light that bounces
  between microfacets added back (Fdez-Aguera 2019), without which rough metals look too dark. Occlusion hides more
  of the reflections of the surroundings on smooth surfaces and at grazing angles (Lagarde 2014), and reflections a
  normal map tilts below the surface's geometric horizon fade out, as the surface itself hides them
  (`GetReflectionOcclusion()`). Materials can also be double-sided: positive `transmission` splits direct diffuse
  energy between the visible and opposite hemispheres, using the view-oriented normal. Zero preserves legacy
  double-sided shading. Materials can carry a clear
  lacquer layer, `clearcoat` with its `clearcoatRoughness`, which adds sharp untinted reflections over the paint
  under it, as car paint; and project their textures from world space
  (`worldTextureSize`), their normal maps then tilting the surface along the world axes the texture is laid out on.
  Projected textures can take a second, finer sample of the normal map up close (`detailNormalScale`, fading with
  distance, `detailNormalSize` defaulting to a quarter of the world texture size), and a slow world-space variation
  of the albedo (`macroVariation`) breaks up tiled patterns such as terrain's. Foliage darkens toward the middle
  of its instance's bounds (`crownOcclusion`): the vertex shaders hand the bounds to the fragment shader, which
  scales the material's occlusion by how far out of the middle the pixel is, so a crown of cards shades as the mass
  it is; per vertex it would miss meshes whose vertices all lie on their bounds, as a box's corners do.
  Clearcoat attenuates base direct light by its half-vector Fresnel and base environment diffuse/specular by
  one/two view-Fresnel factors. Its own GGX lobe samples probes at the coat roughness, filtered by screen and mip
  normal variance. Existing custom shaders keep the original `SurfacePoint` and `LightSurface(surface)` contract;
  an overload accepts the three layer factors. `material_detail.hlsl` shares projected detail fading, robust tangent
  alignment and world-anchored macro noise with custom terrain shaders.
  Standard meshes compile separate coated/uncoated fragment variants from `mesh_material.hlsl`. Only positive
  clearcoat selects the coated variant; its cull, skin, transparency and depth-prepass pipelines are made on demand.
  This keeps the extra probe loop and GGX lobe out of ordinary surfaces' register allocation.
  Projected from the world, blocks side by side continue each other's pattern, but the textures stay put as a mesh moves
  and slide across it, so meshes that move project from their own space instead (`MeshRenderer::SetTextureSpace()`,
  `RenderMeshDesc::textureSpace`): along their axes from their origin, at the world's scale, so the textures keep their
  size however the mesh is scaled. The instance data says which, in the normal matrix's last column, which turns nothing
  (see `GetNormalMatrix()`), and the vertex shaders hand the fragment shader the position, normal and axes the textures
  are projected by.
  Normal, metallic-roughness and occlusion textures hold data, so they are imported with `srgb` off; models do this
  for the images they use only that way. A material's `alphaMode` says what its alpha does: `Opaque` ignores it,
  `Cutout` drops pixels below `alphaCutoff` (in shadows too) for leaves and grates, and `Transparent` lets what is
  behind show through as much as alpha says while reflecting at full strength, as glass does. Transparent surfaces
  are drawn after the others, sorted from the farthest to the nearest by the center of their bounds, without writing
  depth, and cast no shadows; surfaces that cross each other can still sort wrongly. glTF's `alphaMode` (`OPAQUE`,
  `MASK`, `BLEND`) and `alphaCutoff` are imported as these.
- Meshes (`MeshData`) are vertices with a position, a normal, texture coordinates and a tangent, the direction the
  texture's u grows along the surface, with in `w` the side its v grows on (the bitangent is
  `cross(normal, tangent.xyz) * w`), in which normal maps are read. Models use the tangents their glTF files give,
  and `GenerateTangents()` makes the others with MikkTSpace, as normal maps are baked, splitting vertices that need
  two; `PrimitiveMeshes` call it, and so must code that builds meshes itself and uses normal maps. Triangles with
  two corners in one place are left out of MikkTSpace, which searches every triangle for each of them, and their
  corners take their vertices' tangents: a mesh with many, as grass whose blades end in a point, would otherwise take
  minutes to import.
- `TextRenderer`: SDF text in its entity XY plane, optionally camera-facing; see [Runtime UI and text](runtime_ui.md).
- `SpriteRenderer`: a texture or color on a rectangle in its entity's XY plane, for 2D.
- Lights: `AmbientLight`, `DirectionalLight`, `PointLight` and `SpotLight`. Up to `Renderer3D::MaxLights` (see Clustered
  lights) light each frame. Intensities are illuminance, in units where 1 makes a white matte surface facing the light
  show white before exposure: ambient and directional lights give theirs to every surface, and point and spot lights
  give theirs at one unit of distance and fall off with the square of the distance (so their intensity is a luminous
  intensity, like candelas). Their falloff is windowed to reach nothing at their range, which changes little up to half
  of it; a bulb lighting a room a few units across is about 10, the point and spot lights' default. Lights can cast
  shadows: the first directional light through cascades, and point and spot lights through tiles of a shared shadow
  atlas.
- `Sky`: an atmosphere lit by the scene's brightest directional light, which turns from day to sunset to night as
  that light turns, and lights the scene with the sun through the air and with its own light from all around (see
  [The sky, clouds, stars and the moon](sky.md) for how the air is integrated). When
  the sky changes, `Renderer3D` captures that light into a cube map (without the sun's disc, which the directional
  light already is), blurs it into the mip levels of a second cube for each roughness (GGX, as split-sum image-based
  lighting does) and projects its irradiance onto nine spherical harmonics. Surfaces then scatter the irradiance
  along their normal and reflect the blurred sky along their mirror direction, so the ground's color lights
  undersides and metals mirror the sky. The sky is drawn as bright as it lights the scene, its radiance times pi in
  the units surfaces are shown in, so what is in the shade looks lit by the sky above it, blue under a clear sky, and
  about a fifth as bright as the sunlit ground under a high sun, as it is outdoors. Once the sun has
  set, the moon opposite it lights the night the same way, as a directional light that casts the shadows in the
  sun's place and as the faint blue sky it scatters (`GetMoonlight()`), far brighter than the real moon so that nights
  are dark but not black. `GetStats().skyLightingUpdates` tells when a capture happened. A sun that moves every frame,
  as a day cycle moves it, is captured again only once it has moved a quarter of a degree (`HasSameLighting()` in
  `renderer_3d_sky.cpp`): each capture is some forty small passes, about half a millisecond at 1080p on a GTX 1660,
  for a change in the light no one sees until it adds up. Any other change to the sky captures it at once. What lies
  under cover gets less of it (see [Light from all around](#light-from-all-around)).
- `ReflectionProbe`: a reflection probe at its entity, lighting a box of `size` centered on it, along the world's
  axes, with its `blendDistance` and `intensity`; each component has an id of its own, which keeps its capture, and
  `Refresh()` captures it again, as when the time of day changed around it.
- `IrradianceVolume`: an irradiance volume of `size` centered on its entity, with `probesX`, `probesY` and `probesZ`
  probes, `blendDistance`, `intensity` and `refreshContinuously`; it starts over when its entity moves, and
  `Refresh()` captures its probes again.
- `Fog`: exponential height fog from its entity's height, thick below it and thinning above it as `heightFalloff`
  says, clear up to `start`; `density` is how much light it takes per unit of distance. Surfaces fade into its color
  (which may be above 1, as lit fog is) before tonemapping, and so does the sky toward the horizon, so the two meet
  there in the same color. Its glow (`FogData::glow`) adds light toward a direction, through a phase that scatters
  mostly forward (`include/fog.hlsl`, which every shader that fogs shares), as haze glows around the sun. With
  `colorFromSky` (on by default in the component), `SetFogFromSky()` gives it both from the sky drawn with it each
  frame: the sky a few degrees above the horizon toward the sun (or the moon at night), away from it and across, fitted
  to the color across plus the glow, so far surfaces fade into the sky behind them at every hour.
  `Renderer3D::DrawFog()` takes a `FogData` directly.

## The rendering benchmark

`spot_benchmark` (`tests/benchmark/`) renders a scene of 10,000 meshes and 200 lights under the sky, its sun and a few
shadowed point and spot lights, through a camera circling it, as games draw scenes, without vsync. After warming up it
times 600 frames and prints their mean, median, 95th percentile and worst times, the last frame's counts of meshes, draw
calls and lights, the GPU's time for shadows and the opaque pass (`Renderer3D` times them with GPU timers), and the
costliest profiler scopes. `--grid 316` makes it about 100,000 meshes, and `--lods 1` gives its spheres a coarser level
of detail. It culls on the GPU (`Renderer3DConfig::gpuCulling`), and `--gpu-culling 0` on the CPU. Run its Release build
when rendering changes, and compare with the times of the build before the change:

```sh
cmake --build --preset msvc-release --target spot_benchmark
./build/msvc/tests/Release/spot_benchmark      # --frames <count> --warmup <count> --grid <meshes on a side> --lods 1
```

With `--scene <file> --assets <imported folder>`, it times a project's scene instead, its cameras off, with
`--lamps <count>` lamps (48 by default) spread over it, a quarter of them spots and an eighth casting shadows; the


## Golden-image tests

`tests/golden_tests.cpp` renders reference scenes as games show them, through `SceneRenderer` (without
multisampling, dithering or bloom, which vary the most between GPUs), and compares them with the images stored in
`tests/golden/`: PBR spheres from dielectric to metal and smooth to rough, cutout and transparent surfaces with
shadows, a normal-mapped wall, and the glTF sample models DamagedHelmet and AlphaBlendModeTest, which the build
downloads into the build folder (pinned and checked by hash; `SPOT_DOWNLOAD_SAMPLE_MODELS=OFF` skips them). A render
may differ from its image by a few steps here and there, as GPUs round differently, but not by more than 12 steps
in over 0.3% of its pixels, nor by a mean of more than a step. A failure leaves the render and an image of its
differences in the build's `tests/golden_output/`. When a change to how things look is meant, run the tests with
`SPOT_UPDATE_GOLDEN=1` to store the new images, look at them, and commit them with the change.

## Not there yet

Culling and instancing come in the roadmap's rendering milestone M7.

## Particles

SceneRenderer and editor viewports draw instanced HDR particles before post processing.
See [Particles](particles.md) for the code-only renderer (`ParticleRenderer`, which draws plain `Particle` arrays with `ParticleDrawSettings`), sorting, flipbooks and readable camera depth.
`Renderer3D::RenderCameraDepth()` exposes an optional single-sample opaque/cutout depth pass from the
last frame's submissions, useful when a consumer needs readable depth from a multisampled view.

Games can apply per-user quality with `Application::SetRenderingSettings()` without resetting input bindings or changing project defaults. The renderer is rebuilt at the next scene render; `GetRenderingSettings()` and `GetRenderingRevision()` let custom hosts follow the same runtime configuration. The editor game view uses the public SceneRenderer path and follows these changes too. What a player adjusts of the image over any scene's look, whether it comes from a `PostProcessing` component or the settings, is `Application::SetDisplayAdjustments()`: brightness, contrast and bloom multiply what the scene asks for, and its vignette darkens the corners over the scene's own; none of them rebuilds anything, so they can follow a slider.

Skinned meshes use `SkinnedMeshRenderer` or `Renderer3D::DrawSkinnedMesh()` with a second
vertex stream and per-instance joint palettes. Color, shadows, readable camera depth and
editor picking use the same deformation. Bounds padding covers animation beyond the bind mesh;
see [animation](animation.md).

## CPU geometry in the foundation

`MeshData`, its vertices and submeshes live in `spot/graphics/mesh_data.h`. Procedural generation, normals,
tangents and bounds are CPU operations and need no graphics device. `BoundingBox` and `BoundingSphere` are in
`spot/core/math/bounds.h`. Start there when sharing geometry between rendering, physics and custom tools;
`Mesh::Create()` in the rendering API uploads the CPU geometry when drawing is needed.

## Asset loader setup

Before loading GPU or rendering assets, call `RegisterGraphicsAssets(assets, device)` and
`RegisterRenderAssets(assets, device)`. The graphics layer owns texture decoding and GPU creation; rendering owns
meshes, materials, models, fonts and sprite atlases. Register animation separately for animated models. Decoding,
font rasterization and unsupported texture-block decompression run on workers; GPU creation and reference resolution
run when the calling thread finishes the load. Loaders are local to the supplied manager.

### Planar mirrors

`PlanarMirror` is a rectangle in its entity's local XY plane, facing +Z, with its size set by the world scale.
`SceneRenderer` captures it only when the viewing camera is in front, within `maxDistance`, and its rectangle
intersects the camera frustum. Each visible mirror costs an additional scene view at `resolution` squared
pixels (512 by default). Captures use a separate renderer without shadow maps, ambient occlusion or volumetric
clouds, lit by the main renderer's reflection probes and irradiance volume as its last frame left them
(`Renderer3D::UseProbesOf()`), rather than capturing them all again for the mirror. Mirror surfaces are composited with depth testing into the main HDR image before post-processing;
reflections do not recursively draw other mirrors.

The capture eye is reflected across the mirror plane. An off-axis perspective projection fits the rectangle
exactly, with the near plane at the surface to clip geometry behind it. `Camera3D::projectionOverride` supplies
this projection through the public rendering interface. The reflected camera sees `reflectionMask`, independent
of the main camera, so a player's hidden body can appear. Scene entities remain identified by their components;
only GPU targets and matrices are retained between frames. Captures refresh each visible frame, including animation.

`Renderer2D::GetDevice()` exposes the renderer's graphics device for widgets that cache generated textures.
A circular weapon wheel can cache a ring-sector mask for its current number of items.

`FontAtlas` includes printable ASCII, Latin-1 and U+221E (infinity), so UI counters can render unlimited ammunition
with the same font, size and alignment as numeric counts. Other unsupported code points retain the question-mark fallback.
