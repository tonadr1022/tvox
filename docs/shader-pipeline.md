# Shader pipeline

The built-in shaders are cooked engine assets. Each macOS app build stages a
manifest and compiled Metal libraries at `Contents/Resources/shaders`. The
renderer loads them through the same resource-path lookup used for the bundled
project and font.

## Everyday use

- Edit Slang and re-run `./build_run.sh`, or restart the debugger. The build
  checks the shader cache even when the executable is up to date.
- Run `./scripts/compile-shaders.sh` to cook without building the app. It prints
  the immutable generation directory. `TVOX_SHADER_OUTPUT` selects the cooker
  cache, which defaults to `build/shaders`.
- Run `./scripts/package.sh <output.app>` to build and sign a distributable
  bundle. See [Building on macOS](build.md) for setup and commands.

## Shader references and caching

- Slang declares entry points and stages with `[shader(...)]`. The cooker
  discovers them and uses `<module path without .slang>:<function>` as the
  shader ID. Pipeline definitions refer to those IDs directly. Update a
  pipeline's reference when moving or renaming its entry point.
- Compute entry points that need distinct typed roots in one module can use
  `GPU_ENTRY_ROOT(Type)` in their parameter lists and access the root through
  `g_entry_root`. The cooker checks the generated Metal binding against the
  renderer's root slot, `buffer(0)`.
- The [cook configuration](../resources/shaders/cook.toml) sets the input roots
  and Metal target options. The cooker tracks compiler and SDK identities,
  target flags, and transitive inputs. It updates the cache's `active` link only
  after a generation is complete. Each app build stages the generation returned
  by its cook.
- The renderer validates the manifest and checks the required IDs and stages
  as it creates pipelines during startup. Changes to shared C++/Slang headers
  can rebuild both the native executable and the affected shader libraries.

For cooker changes, run pytest with `TVOX_TEST_SLANGC` set and run
`./build_run.sh --frames 200` on a Metal Mac.
