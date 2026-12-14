# Building on macOS

Use macOS 26+, Xcode, CMake 4.1+, and Ninja for native builds. Cooking shaders
requires uv, Xcode’s Metal toolchain, and Slang 2026.18.2+. Set `TVOX_SLANGC=/path/to/slangc`
if PATH selects a different compiler.

```sh
git submodule update --init
./build.sh
./build_run.sh --frames 200
./scripts/package.sh build/dist/tvox.app
```

`build.sh` builds the executable only. Select a preset with `--preset` or set
`TVOX_BUILD_CONFIG` for both build and run. The Xcode preset defaults to Debug
and accepts `TVOX_XCODE_CONFIG`. The runner cooks shaders into a development
package, opens the app in the foreground through macOS LaunchServices, and
waits for it to close. Bounded runs use the bundled Cube scene by default and
skip the Metal HUD. Set `MTL_HUD_ENABLED=0` or `1` to
override the HUD setting. To open the Sponza scene, install the
[optional model](../resources/models/README.md) and pass `--project "$PWD/resources"`.

`scripts/package.sh` stages a self-contained app at a new path, embeds the shader
package, and signs it. It uses ad-hoc signing by default and accepts a signing
identity with `--identity`.

## Shader iteration

```sh
./scripts/compile-shaders.sh
./scripts/compile-shaders.sh --target metal --output build/custom-shaders
```

Mark entry functions with Slang's `[shader(...)]` attributes. The renderer
addresses each entry by its root-relative module path and function name, for
example `meshlet:task_main`. Shader source edits only require a cook and an app
restart. Changes to headers shared with C++ can also require a native rebuild.
The cooker prints the selected package directory. Pass that directory to
`./build_run.sh --shader-package` to use it explicitly.

The cooker applies [PR 23](https://github.com/sebbbi/NoGraphicsAPI/pull/23) to
a temporary shader include. Remove the [patch](../resources/shaders/nographicsapi-pr23.patch)
and overlay when updating to a NoGraphicsAPI revision that includes the fix.
See the [shader pipeline spec](shader-pipeline.md) for cache and publication details.

## Tooling checks

```sh
uv run --locked ruff format --check
uv run --locked ruff check
uv run --locked ty check
uv run --locked pytest
TVOX_TEST_SLANGC=/path/to/slangc uv run --locked pytest
```

GitHub Actions runs the Python checks and offline Metal cook on hosted runners.
The manually dispatched GPU smoke job uses the runner named by
`TVOX_GPU_RUNNER`. That runner needs a usable Metal device, the native
toolchain, Slang on PATH, and a graphical session.

Ninja presets update `build/active` for clangd and clang-tidy. Override it
with `./scripts/tidy.sh -p build/Debug src/main.cpp` or `TVOX_BUILD_DIR=build/Debug`.
The pre-commit clang-tidy hook checks naming, braces, constexpr, and increments
in conditions. Use `clang-tidy -p build/active --header-filter='^$' src/main.cpp`
to run the broader editor rules on a single file.

With shared SDL, CMake looks for `ld64.mold` or `mold-macho` in `build/tools`
and PATH. Use `-DTVOX_MOLD_MACHO=/path/to/ld64.mold` to select a Mach-O build
explicitly. Static SDL and machines without mold use Apple's linker.
