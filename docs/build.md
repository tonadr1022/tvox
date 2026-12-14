# Building on macOS

Native builds require macOS 26+, Xcode, CMake 4.1+, and Ninja. Shader cooking
also requires uv, Xcode’s Metal toolchain, and Slang 2026.18.2+ on PATH or set
via `TVOX_SLANGC`.

## Iterate locally

```sh
git submodule update --init --recursive
./build_run.sh --project resources        # Build, cook, and run the live scene
./build_run.sh --frames 200                # Bounded smoke run of the bundled Cube scene
TVOX_BUILD_CONFIG=Release ./build_run.sh --project resources
./build.sh                                # Native build only
./scripts/compile-shaders.sh              # Cook shaders only
```

`build.sh` and `build_run.sh` default to Debug. Set `TVOX_BUILD_CONFIG` to
select another preset. The Xcode preset accepts `TVOX_XCODE_CONFIG` and also
defaults to Debug. The runner executes the app directly, with live logs and
the app’s own exit status.

In Neovim, use **Space o r** and select **Build and run scene** for Debug
or **Build and run scene (Release)** for Release. Use **Space o d** from a
C++ buffer to build Debug, cook its shaders, and launch with CodeLLDB. The
debugger loads the published package from the workspace shader cache.
Press **F5** in the app to cook and reload changed shaders while iterating.
See the [shader pipeline](shader-pipeline.md) for shader overrides and cache behavior.

## Package for distribution

```sh
./scripts/package.sh build/dist/tvox.app
./build/dist/tvox.app/Contents/MacOS/tvox --frames 200
```

Packaging uses the optimized `Distribution` preset, which excludes the
runtime shader cooker. It copies the app to a staging directory, embeds the
cooked shaders, and verifies the signature before publishing the new output.
The staged app carries its sample project, libraries, and shaders and can run
outside the checkout. The command above uses ad hoc signing for local checks.
For distribution outside the App Store, pass `--identity "Developer ID Application: …"`
and submit the signed artifact to Apple for notarization before sharing it.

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
