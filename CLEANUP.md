# Cleanup plan

Temporary: a review of the whole engine, editor and tools (2026-12-14), and the plan that follows from it. Delete
this file once its tasks are done.

## What the review found

The code is in good shape. There are no TODO, FIXME or HACK markers and no `#if 0`, and every architecture rule in
`AGENTS.md` holds: no ImGui outside the editor, no backend headers in public headers, no `Entity*` kept by the
editor, and platform code stays in its files. Most of the size is features, not waste. What is left:

- **Real bugs around saving files.** Several of them can lose user data.
- **Duplication.** The same small helper is written 3 to 8 times, and some algorithms are copied whole (terrain and
  water patches, 2D and 3D contacts, the audio ring buffers).
- **One unused module** (the allocators) and a little dead editor code.
- **Inconsistent style** in a group of files.

This plan removes about 1,300 lines without changing any behavior or look. Bigger cuts would mean removing
features.

How the review was done: every module's central files were read, and the rest was swept for patterns (duplicate
helpers, file I/O, casts, globals, unused classes). Anything that looked unused was also searched for in Rabble and
Hazmat. The importers, shadow and probe rendering, viewport gizmos and the tests were only swept, not read line by
line.

## Status

- **Done:** B1-B4, C1-C3, D1-D5, R1-R5, S1-S6, S12, E1, E4-E6, and Phase 6. Phase 6 inserts braces everywhere
  (`InsertBraces` in `.clang-format`) and separates the definitions of source files once; keeping
  `SeparateDefinitionBlocks` in the configuration would also split the one-line getters that headers group.
- **Waiting:** the sky session's files, `renderer_3d_sky.cpp` (its `Smoothstep`), `cloud_noise.cpp`, `clouds.h`,
  `ragdoll.cpp` and `gpu_tests.cpp`, which Phase 6 left unformatted; S7, S8 and S10.
- **Dropped after a closer look:**
  - S9: only one archive backend stubs its fields, so a base class would move the stubs, not remove them.
  - S11: renaming the header churns includes, Rabble's too, for little.
  - E2: `SceneDocument::Undo()` also clears the selection of what is gone, which a shared chain over histories
    would skip.
  - E3: the two prompts differ in flow (the code editor's error line and test hooks, the scene's Save As chain);
    one widget would change the code editor's dialog. B1's fix went into the scene prompt alone.
  - E7: defining `IMGUI_DEFINE_MATH_OPERATORS` for the editor reaches ImGuizmo and the text editor's builds, for 20
    lines.

## Phase 0: bugs (first, each with a test)

### B1. The editor's "save changes?" prompt can lose the scene

In `editor/scene/scene_workspace.cpp:744-770`, pressing **Save** calls `Save(*document)` and then always calls
`proceed()`. But `SceneWorkspace::Save()` returns `void`:

- It refuses while that scene is playing (`scene_workspace.cpp:197`).
- `SceneDocument::Save()` can fail (`scene_document.cpp:152`).

`proceed()` then closes the document through `Remove()`, which also deletes its crash-recovery backup
(`scene_workspace.cpp:665`). A failed save therefore closes the scene and drops both the changes and the backup.

Fix: `Save()` returns whether it saved, and the prompt goes on only when every save succeeded, as
`CodeEditorPanel::DrawSavePrompt()` already does.

### B2. File writes are neither checked properly nor atomic

Thirteen writers check the stream before it is flushed, so a write that fails on flush (a full disk) is reported as
success. They are:

- `asset_file.cpp:65`, `asset_manifest.cpp:58`, `asset_pak.cpp:158`, `material_source.cpp:121`
- `image.cpp:106`, `asset_meta.cpp:137`, `input_action.cpp:413`, `game_settings.cpp:146`
- `scene_serialization.cpp:664`, `editor_settings.cpp:128`, `project.cpp:105`
- `luau_tooling.cpp:104`, `project_templates.cpp:247`

These and the editor's scene and prefab saves (`scene_document.cpp:142,147`, `prefab_actions.cpp:20`) also
truncate the file in place, so a failed write leaves a damaged scene, prefab, material, project or `.meta` file. A
damaged `.meta` file loses asset ids, and every reference to that asset breaks with them.

Only `save_data.cpp:29-55` and `code_editor_panel.cpp:41-69` write safely, and each has its own copy of the code.

Fix: one `WriteFile(path, bytes)` in `core/io/file_io.h` that writes a temporary file, closes and checks it, then
renames it over the target, keeping the Windows fallback that both copies have. Every writer above uses it, and the
two copies go away. Image and pak writes can stay non-atomic but use it for the close-then-check.

### B3. The MCP server writes in text mode

`tools/cli/mcp_server.cpp:509,565,631,689,700` open the file with `std::ofstream out(path)`, which writes CRLF line
endings on Windows. Every other writer uses binary mode. B2's helper fixes this.

### B4. Joints are recreated in an order that changes between runs

`PhysicsWorld::ReleaseJoints()` (`physics_world_joints.cpp:48-57`) walks an
`unordered_map<const Joint*, …>` (`physics_world.h:212`). Joints therefore go back to the pending list in an order
that depends on pointer hashes, so runs are not reproducible. `BreakJoints()` sorts by entity id precisely to keep
runs reproducible.

Fix: sort the joints taken from the map by entity and joint id, in both places. Keying the map by `Joint*` would
not drop the `const_cast`s, since `FindJoint()` takes a `const Joint&`, so the key stays.

## Phase 1: cut what is unused

- **C1. Remove `core/memory/memory.{h,cpp}`** (`LinearAllocator`, `PoolAllocator`, `ObjectPool`, `MemoryTag`,
  `Memory::Track`), with `tests/memory_tests.cpp`, `docs/internals/memory.md` and its index entry.
  - Commit d472eac added them on 2026-10-15 for the retired roadmap.
  - Nothing in the engine, editor, tools, Rabble or Hazmat uses them.
  - The engine never counts its memory by tag, so the usage they report is always empty.
  - About 450 lines.
  - They aimed at a real goal: no allocations per frame on hot paths. The engine reaches that by keeping its
    buffers from frame to frame instead (S12). If a profile ever calls for these allocators,
    `std::pmr::monotonic_buffer_resource` and `std::pmr::unsynchronized_pool_resource` do the same job and work
    with `std::pmr::vector`; git keeps the old code.
- **C2. Remove the play-mode tint in the editor that does nothing** (`editor_application.cpp:478-495, 538-540`).
  `Amount = 0`, so it pushes 8 unchanged colors every frame.
- **C3. Delete the stray CTest output `Testing/` at the root** and add it to `.gitignore`.

## Phase 2: shared helpers in `core/` (land first; later phases use them)

- **D1. File reading.** `ReadFile` and `ReadTextFile` next to `Detail::ReadFileBytes`. They replace
  `sound.cpp:50`, `code_build.cpp:45`, `luau_tooling.cpp:84`, `code_editor_panel.cpp:31`, `prefab_actions.cpp:14`
  and `mcp_server` reads. `WriteFile` comes from B2.
- **D2. Text.** `ToLower` and `EqualsIgnoreCase` in a small `core/text` header. They replace 8 copies:
  - `animation_binding.cpp:19`, `asset_type.cpp:76`, `fbx_reader.cpp:141`, `model_importer.cpp:78`
  - `asset_browser_model.cpp:15`, `script_editor.cpp:129`, `asset_inspector.cpp:75`, `luau_tooling.cpp:92`
- **D3. UTF-8.** `EncodeUtf8` and next/previous code point boundaries in `core/io/utf8.h`.
  - The encoder replaces the hand-written one in `ui_widgets.cpp:58-80`.
  - The boundary helpers replace 5 copies: `ui_widgets.cpp:42-56`, `console_input.cpp:120`,
    `console_overlay.cpp:18`, `editor/imgui/widgets.cpp:65` and `asset_browser_panel.cpp:100`.
- **D4. Math.** `Smoothstep`: 3 copies, in `atmosphere.cpp:72`, `renderer_3d_sky.cpp:105` and
  `terrain_surface.cpp:72`.
  - Dropped after a closer look: the three integer hashes (`cloud_noise.cpp`, `water_surface.cpp`,
    `terrain_foliage.cpp`) and the three `Enclose()` functions (`renderer_3d_worlds.cpp`, `terrain_foliage.cpp`,
    `thumbnail_cache.cpp`) are different algorithms, not copies. Making them one would change the water's noise,
    where plants grow, foliage levels of detail and how thumbnails are framed.
- **D5. JSON.** One `Detail::DumpJson` replaces 3 copies: `asset_meta.cpp:18`, `scene_serialization.cpp:123` and
  `prefab_editing.cpp:27`. It also picks one trailing-newline rule; today meta files end with a newline and scenes
  do not.

## Phase 3: rendering

- **R1. Terrain and water share their patch quadtree.** `terrain_surface.cpp` and `water_surface.cpp` repeat:
  - the level count;
  - `SelectNode()`: the box-against-planes test, distance-based splitting and morph ranges;
  - the per-view patch buffers and their upload;
  - the pipeline cache keyed by depth state.

  One internal `render/patch_quadtree.h` serves both, about 150 lines less. The box test becomes
  `Frustum::ContainsBox()`, and `Frustum` moves out of `shadow_views.h` into its own header.
- **R2. `DepthState` gets `operator== = default`**, which removes `HaveSameDepth()` (`terrain_surface.cpp:77`,
  `water_surface.cpp:74`).
- **R3. One growable-buffer helper in the public graphics API.** 11 places grow a GPU buffer with 4 different
  policies:
  - `UploadStorage` in `renderer_3d_internal.h`;
  - `bit_ceil` in terrain and water;
  - `capacity *= 2` loops in `line_renderer.cpp:112`, `renderer_2d.cpp:195` and `renderer_3d_worlds.cpp:192`;
  - exact sizes in `renderer_3d_meshes.cpp`, `renderer_3d_shadows.cpp:211`, `imgui_renderer.cpp` and
    `viewport_renderer.cpp`.

  The helper is public because engine features use only the public graphics API, and games get it too.
- **R4. `GetMipSize()` in `texture.h`** replaces 3 `GetLevelSize()` copies in the backends:
  `nvrhi_device.cpp:18`, `nvrhi_render_context.cpp:21` and `sdl_gpu_resources.cpp:142`.
- **R5. Shared HLSL culling.** `IsInView()` and `InSizeRange()` are copied in `mesh.vert.hlsl`,
  `shadow.vert.hlsl` and `world_cull.comp.hlsl`; they move to `include/instance_culling.hlsl`. The misplaced
  comment that two of those copies share goes with them.

Wait for the session working on the sky and clouds to commit before touching `renderer_3d_sky.cpp`,
`atmosphere.cpp` or `cloud_noise.cpp`.

## Phase 4: scene, systems, runtime

- **S1. 2D and 3D contacts share one algorithm.** Both collapse contacts to one per pair (keeping the hardest
  hit), diff the sorted pair lists into Enter/Stay/Exit, and send each phase to listeners. Compare
  `physics_world_contacts.cpp:106-230` with `physics_world_2d.cpp:192-275`. Extract a template contact tracker and
  one dispatch helper.
- **S2. One layer-matrix type for both physics worlds.** The two disagree today:
  - 2D silently ignores bad layers and hard-codes 32; 3D asserts and uses `Entity::LayerCount`.
  - 2D `SetLayerMask()` calls `SetLayerCollision()` 32 times, re-uploading the masks to Box2D each time
    (`physics_world_2d.cpp:18-38`).
- **S3. One lock-free frame ring for audio.** `LiveAudio` (`live_audio.cpp:22-71`) and `SoundStream`
  (`sound_stream.cpp:26-72`) each implement it.
- **S4. `Scene::ForEachComponent()` (`scene.h:285-376`) has three merge strategies:** one list, a linear merge for
  up to 8 lists, and a heap merge beyond. Keep the single-list case and the heap merge, and move the merge out of
  the header template into a function that takes a callback.
- **S5. Two small cleanups in `Scene::Update()`.** It walks the scheduled list twice with identical loops
  (`scene.cpp:270-287`). `RunHook()` gets hook names by parsing `"Components::OnUpdate"` (`scene.cpp:393`); pass
  the name instead.
- **S6. `Component::Invoke()` and `InvokeRepeating()` repeat the same guard and lazy creation**
  (`component.cpp:26-51`).
- **S7. Split `network_system.cpp` (1,456 lines)** into a server half and a client half, as `physics_world_*.cpp`
  and `renderer_3d_*.cpp` are split. Break `ServerSend()` (170 lines) and `ClientReceiveSnapshot()` (145 lines)
  into named steps (collect candidates, write a snapshot, spawn an object).
- **S8. Split `LuauRuntime`**, about 1,000 lines in one class in `luau_runtime.cpp`, by concern: values and
  marshalling, profiling, compiling and exports.
- **S9. An `ArchiveVisitor` base with no-op fields**, so a backend that looks at one kind of field does not stub
  15 overloads (`dev_tools_module.cpp:58-107`).
- **S10. Move each `AssetTypeOf<>` specialization next to its type,** as `prefab.h` already does. Today
  `asset_manager.h` forward-declares render, audio and animation types for 13 of them, so `assets/` knows modules
  above it.
- **S11. Rename one of the two `asset_type.h` headers** (in `core/ids/` and `assets/`), for example to
  `assets/asset_type_names.h`.
- **S12. Keep buffers across frames where hot paths still allocate.** None of these has been measured; each fix
  reuses a buffer the way `PhysicsWorld::m_contactBuffer` already does.
  - `Scene::ForEachComponent()` allocates its cursor list whenever several types match (`scene.h:325`). That
    happens every frame for `ForEachComponent<Light>` in `scene_drawing.cpp:55`, since four light types match, and
    for `ForEachComponent<Component>` in `ui_system.cpp:170`.
  - The terrain and water allocate their patch list per view per frame (`terrain_surface.cpp:392`,
    `water_surface.cpp:403`); this joins R1.
  - The network server allocates a candidate list and a set per client per send (`network_system.cpp:955,1010`);
    this joins S7.

## Phase 5: editor and tools

- **E1. One action table for the editor.** Each shortcut is written three times today, which can drift:
  - the menus (`DrawMainMenu`, `DrawFileMenu`);
  - `HandleShortcuts()` (`editor_application.cpp:1109-1193`);
  - the help window's lists (`shortcuts_window.cpp:17-80`).

  One table of name, icon, chord, enabled and run drives all three.
- **E2. One focus chain.** `Undo()`, `Redo()` and `GetFocusedHistory()` repeat the same chain of code editor, then
  inspector, then scene (`editor_application.cpp:1078-1107`).
- **E3. One save-changes prompt widget.** Today there are two different dialogs for the same question, with
  different layouts and keys (`code_editor_panel.cpp:605-657`, `scene_workspace.cpp:707-773`). The shared widget
  also carries B1's fix.
- **E4. `Project::Find(path)` in `tools/project`** replaces 3 lookups for a project file: `cli/main.cpp:97`,
  `cli/mcp_server.cpp:56` and `editor_application.cpp:67`.
- **E5. One selection helper** replaces 3 copies of `GetIds()`: `entity_inspector.cpp:64`,
  `entity_actions.cpp:121` and `scene_commands.cpp:41`.
- **E6. Const camera getters** on `SceneView`, which remove the `const_cast`s at
  `editor_application.cpp:1045,1191`.
- **E7. `IMGUI_DEFINE_MATH_OPERATORS` for the editor target,** instead of hand-written `ImVec2` operators
  (`asset_icons.cpp:20-38`).

## Phase 6: consistency (last, when no other session has changes)

Some files use a compressed style, unlike the rest: no blank lines between functions, `if` without braces, and
one-letter parameters (`o`, `d`, `dt`). They are:

- `ui_widgets.cpp`, `ui_input_system.cpp`, `box2d_simulation.cpp` and `physics_world_2d.cpp`;
- the `script_*.cpp` files and `luau_runtime.cpp`;
- `task.cpp`, `animator_controller.cpp`, `sprite_atlas.cpp`, `tilemap.cpp` and `particle_simulation.cpp`.

Add `InsertBraces: true` and `SeparateDefinitionBlocks: Always` to `.clang-format`, reformat everything in one
commit, and rename the one-letter parameters.

## Reviewed and kept

- **Both graphics backends,** NVRHI for features and SDL_GPU for Metal and consoles (the backends decision). The
  `ToSdl` and `ToNvrhi` conversions belong in each backend.
- **The language-neutral scripting layer** (`ScriptRuntime` and its registries), kept by the 2026-10-23 decision
  to make Luau the only language.
- **`NetRateLimit`, `NetDiscovery`, `VoiceStream`, `TerminalConsole` and `TweenSystem`.** The engine does not use
  them, but Rabble does.
- **The hook-skipping trick in `Component`.** Its default `OnUpdate()` marks the type as not overriding the hook,
  so an override that calls the base hook disables that hook for its whole type. The gotcha is documented. The
  alternative, detecting overrides at compile time, cannot work with `final` components and protected hooks.
- **The hand-painted asset icons,** which are a chosen look.

## How to run it

- **Order:**
  1. Phase 0 and C1-C3.
  2. Phase 2, which the rest uses.
  3. Phases 3, 4 and 5, in parallel worktrees since they touch separate files.
  4. Phase 6, last.
- **Behavior must not change:** golden images unchanged, and existing tests unchanged except where an API moves.
  Bugs B1-B4 each get a test.
- **Verification:** one build and one full headless run per phase. The GPU suite runs on both backends after R1,
  R3 and R5. Build Rabble against the result after phases 1-4.
- **Docs:** each change updates its internals page in the same commit (memory, rendering, terrain, water,
  physics, audio, editor, tools).
