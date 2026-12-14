# Building on macOS

Native builds require macOS 26+, Xcode, CMake 4.1+, and Ninja. Shader cooking
also requires uv, Xcode’s Metal toolchain, and Slang 2026.18.2+ on PATH or set
via `TVOX_SLANGC`.

```sh
git submodule update --init
./build.sh                                # Native build only
./build_run.sh --frames 200               # Build, cook, and smoke-test the Cube scene
./scripts/compile-shaders.sh               # Shader-only cook
./scripts/package.sh build/dist/tvox.app   # Stage and sign a standalone app
```

The default build preset is Release. Set `TVOX_BUILD_CONFIG` to change it.
The Xcode preset defaults to Debug and accepts `TVOX_XCODE_CONFIG`.
See the [shader pipeline](shader-pipeline.md) for shader iteration and cache behavior.

## Checks

```sh
./scripts/format.sh <files>
./scripts/tidy.sh <files>
uv run --locked ruff format --check
uv run --locked ruff check
uv run --locked ty check
uv run --locked pytest
```

Set `TVOX_TEST_SLANGC` to the compiler path to include the offline Metal test.
