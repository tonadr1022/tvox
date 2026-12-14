# Shader pipeline

The uv-managed cooker owns discovery, compilation, caching, and publication for Metal. CMake builds the native app independently. The renderer resolves shader IDs and passes cooked bytecode to the RHI.

## Everyday use

- Run `./scripts/compile-shaders.sh` to cook shaders on their own. It prints the immutable generation directory. The cache defaults to `build/shaders` and contains an `active` symlink to the most recently published generation. Set `TVOX_SHADER_OUTPUT` to use another cache for shell runs and in-app cooks.
- Run `./build_run.sh` to build, cook, and launch against that cook's generation. The debugger runs the same native build and cooker commands and uses `build/shaders/active`.
- Press **F5** in a development build to cook changed shaders while rendering continues. The app replaces the pipelines only after the cook and pipeline creation succeed. Compiler diagnostics go to the launch terminal. Changes to C++-shared layouts or threadgroup constants require a native rebuild.
- Set `TVOX_SHADER_PACKAGE` or pass `--shader-package <directory>` to use an existing package. The command-line option takes precedence. The runner skips cooking when a package is supplied.
- Run `./scripts/package.sh <output.app>` to embed a complete generation in `Contents/Resources/shaders` before signing. The app uses that location when launched without a shader override. See [Building on macOS](build.md) for setup and tooling commands.

## Invariants

- **Slang declares entry points.** Use `[shader(...)]` in `resources/shaders/passes`. IDs are `<module path without .slang>:<function>`, such as `meshlet:task_main`. The manifest records the stage and native export name. Keep target settings and ordered include roots in [cook.toml](../resources/shaders/cook.toml). The temporary NoGraphicsAPI overlay takes precedence.
- **Discovery and compilation are cached separately.** An edit can rescan all passes. Native jobs use Slang’s transitive depfiles, content hashes, target flags, and compiler and SDK identities. A hit requires a valid record and blob. Adding or removing an input file can invalidate all jobs because include resolution may change. Slang-only edits leave the native build up to date.
- **Publish complete, immutable generations.** Serialize cooks sharing an output directory and recheck inputs before publication. Atomically replace `active` only after the manifest and blobs are ready. The runtime pins the generation when creating a set of pipelines. Failed or interrupted cooks leave the previous package usable.
- **Validate before creating pipelines.** The renderer checks the package schema, target, and required IDs and stages. Blob paths stay inside the selected package.

For cooker changes, run pytest with `TVOX_TEST_SLANGC` set and run `./build_run.sh --frames 200` on a Metal Mac. The offline test checks zero native jobs on a warm cook and selective rebuilds after a shared-header edit.
