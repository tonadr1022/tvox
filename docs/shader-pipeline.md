# Standalone shader cooker

Move shader discovery, compilation, caching, and publication into the `tvox-shaders` command in the `tools/tvox_tools` Python package. It should work from a source checkout before a CMake build directory exists. Start with macOS Metal and preserve the existing shader ABI. Keep the backend boundary explicit so Vulkan can add its own compiler and validation once its shaders build.

## Ownership

| Component | Responsibility |
| --- | --- |
| Shader source | Declare entry points with Slang’s `[shader(...)]` attributes. |
| Cooker | Discover entries, resolve target settings, compile in parallel, track dependencies, and publish a versioned shader package. |
| Build and release scripts | Invoke the cooker for local runs and CI. Stage a completed package in the release bundle before final signing. |
| Renderer and RHI | The renderer resolves shader IDs and creates pipelines. The RHI consumes bytecode and creates native pipeline objects. |

CMake builds the executable and its native dependencies. A CMake convenience target can forward to the cooker with the same arguments as the CLI. CMake configuration can run without Slang or a cooked package.

## Repository tooling

- Use one uv project with a checked-in `pyproject.toml` and `uv.lock`. Install CLI entry points through the package and run them with `uv run --locked`. Use Ruff for formatting and linting, ty for type checking, and pytest for pipeline regression tests.
- Keep native build, launch, release staging, and clang-tidy orchestration in shell. `./build.sh` builds the executable independently of uv. `./build_run.sh` uses it, invokes the Python cooker through `scripts/compile-shaders.sh`, and opens the app in the foreground through macOS LaunchServices.

## Discovery and compilation

- Check in a small TOML configuration for shader roots, ordered include roots, and target profiles. Keep entry declarations in Slang. Derive the shader ID from the module’s root-relative path and entry name. Put stage in the package metadata. Support one default variant initially and add named, explicitly enumerated define sets when a pass needs permutations.
- Use Slang reflection for discovery with the target’s preprocessing settings. Cache discovery by a fingerprint of the shader source and include trees, toolchain, and settings. For the first version, an edit can trigger a scan of every pass, since reflection-only invocations don’t currently emit usable depfiles in this project. Measure that scan separately from native compilation.
- Compile one job per shader ID and target. Move the existing Metal lowering and library creation sequence into the Metal backend. Preserve the ordered include paths, layout flags, deployment target, and patched NoGraphicsAPI include used today. Prepare the overlay in the cooker’s workspace so the shader tool can run on its own.

## Incremental builds and publication

- Record the dependencies from each real Slang compile. Key artifacts by the target, entry and stage, effective compiler arguments, hashes of the source and transitive dependencies, compiler and SDK identities, and cooker schema version. Use normalized repository-relative paths for source inputs. Reuse an artifact only if its record and blob are both valid.
- Rehash known inputs and check that they still exist before a cache hit. When files are added or removed in include roots, conservatively invalidate jobs whose include resolution could have changed. Initially this can mean rebuilding all jobs for that target. This covers a new file shadowing an include without changing the old include’s bytes.
- Build into a temporary directory using bounded parallelism. Compile failures report the shader ID, target, and compiler diagnostics. Cache successful jobs individually, then publish only a complete package. Serialize cooks that share an output root and recheck the input fingerprint before publication so edits during a cook cannot publish a mixed generation.
- Publish an immutable generation containing a manifest and its bytecode files. The manifest records the schema version, target, and each shader ID’s stage, native entry name, relative blob path, and digest. Switch a small current-generation file by atomic rename on the same filesystem. A failed or interrupted cook leaves the previous package usable. Old generations can be pruned separately from publication.

## Local iteration and release

- `./scripts/compile-shaders.sh` becomes a thin wrapper around the cooker. It needs a target and an output root, with defaults for local Metal development. It can run before or independently of a C++ build.
- `./build_run.sh` builds the executable, cooks or reuses the current development package, and passes the selected generation to the renderer through a `--shader-package` override. Restart to load a new generation in the first release. Slang source edits keep the C++ build up to date without regenerating a header.
- `./scripts/package.sh <output.app>` copies one complete generation into the staged app’s `Resources/shaders` before signing. The renderer uses that location by default and validates the manifest version, target, and required entries before creating pipelines. Keep shader binaries and paths inside the selected package. Replace `Artifacts.hpp` with stable shader IDs at the pipeline call sites.

## Migration and acceptance

1. **Prove the cooker independently.** Cook the current Metal entries from a clean checkout without configuring CMake. Compare the entry names and stages against the current set.
2. **Switch local and release workflows together.** Add the runtime package loader and development override, wire the scripts, and remove `src/Shaders.cmake`, generated C++ shader declarations, and the bundle’s per-entry copy and prune rules. Verify the staged bundle creates the Forward, PostProcess, and ImGui pipelines from its own package.
3. **Gate the cutover in CI.** Check that a warm cook launches zero native compiler jobs, editing `post_process_shared.h` rebuilds only its two stages, and adding, renaming, or removing an entry updates the manifest. Exercise deleted dependencies, toolchain changes, corrupt cache entries, and failed or interrupted publication. Run a 200-frame smoke test with the bundled Cube and verify that shader-only edits neither reconfigure CMake nor rebuild the executable.

Defer live reload until the package flow is stable. The next step is to watch published generations in development, build replacement pipelines before swapping at a frame boundary, and retire old pipelines after the last GPU submission that used them completes.
