# Model assets

## Project scenes

The bundled project starts at `resources/scene.toml` in the source tree.
Use `./build_run.sh --project resources` to run against that tree while editing.
For another project, pass its directory with `--project`. The optional `--scene`
path and every `model` path inside a scene are relative to that project root,
including when the scene is in a subdirectory. glTF files resolve their own
buffers and textures relative to the glTF file.

Scenes use `schema_version = 1` and a list of `[[instances]]` with unique `id`
strings, `model` paths, and optional `[x, y, z]` `position` values that default to
the origin. Instances referencing the same model path share its GPU assets.
Use `--model` for a single-file preview.

## Cube

The tracked model is the Khronos glTF Sample Assets Cube by Norbert Nopper
(© 2017 UX3D), released under CC0 1.0. Its entry point is
`Cube/glTF/Cube.gltf`. [Upstream asset and attribution](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e72fc5d446c68161c1c88501b2798adad83480d3/Models/Cube)

## Sponza

For local stress runs, place the Khronos Sponza `glTF` directory and its
`LICENSE.md` under `resources/models/Sponza/`. Keep the textures and binary
buffer alongside `Sponza.gltf`.

Khronos lists the model under the Cryengine Limited License Agreement. The
local files are Git-ignored because the agreement's distribution grant covers
compiled games. [Upstream asset and license](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e72fc5d446c68161c1c88501b2798adad83480d3/Models/Sponza)
[CRYENGINE License Agreement](https://www.cryengine.com/ce-terms)
