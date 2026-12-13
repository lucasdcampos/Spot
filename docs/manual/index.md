# Spot manual

How to make games with Spot. Start with [Getting started](getting_started/install.md), then make
[your first game](getting_started/first_game.md); the guides and the reference are for when you need them.

## Getting started

| Page | What it covers |
|---|---|
| [Installing Spot](getting_started/install.md) | Installing, updating or building Spot, and what each of its programs is for |
| [Your first game](getting_started/first_game.md) | A small game made of a scene and three Luau scripts, from a new project to an exported game |

## Guides

| Page | What it covers |
|---|---|
| [Mirrors](guides/mirrors.md) | Placing flat mirrors and limiting the cost of their reflections |
| [Realistic materials](guides/materials.md) | Linear ORM data, normal-aware roughness mipmaps and material factors |
| [Terrain](guides/terrain.md) | Ground from a heightmap: importing it, its layers, colliding with it and growing plants on it |
| [Water](guides/water.md) | Seas, lakes and ponds: waves, reflections, refraction, foam, and ripples that things stir |
| [Sky, clouds and weather](guides/sky_and_weather.md) | The sky, the kinds and layers of clouds, and weather that turns a clear sky overcast and back |
| [Exposure and post-processing](guides/post_processing.md) | Automatic metering, adaptation, fixed exposure and restrained grading |
| [Scripting](guides/scripting.md) | How scripts run: hooks, fields, finding entities, events, coroutines and writing scripts in your own editor |
| [Characters and animations](guides/characters_and_animations.md) | Importing characters and their animations from FBX or glTF files, such as Mixamo's, with their materials |
| [Multiplayer](guides/multiplayer.md) | Networked objects, who decides what, messages, hosting and joining, and testing over a bad network |
| [Voice chat](guides/voice.md) | Pluggable capture and decoding, per-speaker playback and media transport |

## Reference

| Page | What it covers |
|---|---|
| [Scripting API](reference/scripting_api.md) | Every hook, object and member scripts can reach, generated from the engine |
| [Command line](reference/command_line.md) | `spot new`, `cook`, `build`, `run`, `export`, `pack`, `editor` and `update` |

How the engine works inside, for those who work on it, is in [Internals](../internals/index.md).
