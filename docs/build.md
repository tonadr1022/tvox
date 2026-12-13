# Building on macOS

Use macOS 26+, Xcode with the Metal toolchain, CMake 4.1+, Ninja and Slang 2026.18.2+. If PATH selects an older Slang, add `-DNOGRAPHICSAPI_SLANGC=/path/to/slangc` when configuring each preset.

```sh
git submodule update --init
cmake --preset Release
./build_run.sh --project "$PWD/resources" --scene scene.toml
./build_run.sh --project "$PWD/resources" --scene scene.toml --frames 200
```

The default scene uses Cube models. [Sponza is optional](../resources/models/README.md). The runner uses Release, enables Metal validation, and waits for the macOS app to exit so its output stays available in the task terminal. Bounded `--frames` runs skip the Metal HUD. Interactive runs load it and expose a **Metal HUD** checkbox in ImGui. Set `MTL_HUD_ENABLED=0` or `1` before launch to override either default.

## Iteration

The last configured Ninja preset selects `build/active` for clangd, tidy and shader compilation. Override it with `./scripts/tidy.sh -p build/Debug src/main.cpp` or `TVOX_BUILD_DIR=build/Debug`.

Run `pre-commit run clang-tidy` (or `uvx pre-commit run clang-tidy`) to check only staged source files and headers. The hook checks naming, braces, constexpr and increments in conditions. To run the full project rules on a single file without diagnostics from included headers, use `clang-tidy -p build/active --header-filter='^$' src/main.cpp`.

With shared SDL, CMake looks for `ld64.mold` or `mold-macho` in `build/tools` and PATH. Use `-DTVOX_MOLD_MACHO=/path/to/ld64.mold` to select a Mach-O build explicitly. Static SDL and machines without mold use Apple’s linker.

## Shaders

Run `./scripts/compile-shaders.sh` to compile dirty stages only. Pass a build directory to target another preset. Restart the app to load the new libraries.

[PR 23](https://github.com/sebbbi/NoGraphicsAPI/pull/23) is applied to a build-tree copy of the NoGraphicsAPI shader include. Remove the [patch](../cmake/nographicsapi-pr23.patch) when updating to a revision that includes the fix.
