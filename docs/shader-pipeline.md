# Shader pipeline

The uv-managed cooker owns discovery, compilation, caching, and publication for Metal. CMake builds the native app independently. The renderer resolves shader IDs and passes cooked bytecode to the RHI.

## Everyday use

- Run `./scripts/compile-shaders.sh` to cook shaders without configuring CMake. It prints the generation directory and defaults to `build/shaders`.
- Run `./build_run.sh` to build, cook, and launch. Use `--shader-package <directory>` to select an existing generation. Restart after cooking to load changes.
- Run `./scripts/package.sh <output.app>` to embed a complete generation in `Contents/Resources/shaders` before signing. See [Building on macOS](build.md) for setup and tooling commands.

## Invariants

- **Slang declares entry points.** Use `[shader(...)]` in `resources/shaders/passes`. IDs are `<module path without .slang>:<function>`, such as `meshlet:task_main`. The manifest records the stage and native export name. Keep target settings and ordered include roots in [cook.toml](../resources/shaders/cook.toml). The temporary NoGraphicsAPI overlay takes precedence.
- **Discovery and compilation are cached separately.** An edit can rescan all passes. Native jobs use Slang’s transitive depfiles, content hashes, target flags, and compiler and SDK identities. A hit requires a valid record and blob. Adding or removing an input file can invalidate all jobs because include resolution may change. Slang-only edits leave the native build up to date.
- **Publish complete, immutable generations.** Serialize cooks sharing an output directory and recheck inputs before publication. Atomically replace `current` only after the manifest and blobs are ready. Failed or interrupted cooks leave the previous package usable.
- **Validate before creating pipelines.** The renderer checks the package schema, target, and required IDs and stages. Blob paths stay inside the selected package.

For cooker changes, run pytest with `TVOX_TEST_SLANGC` set and run `./build_run.sh --frames 200` on a Metal Mac. The offline test checks zero native jobs on a warm cook and selective rebuilds after a shared-header edit.
