# Building on macOS

Use macOS 26+, Xcode with the Metal toolchain, CMake 4.1+, Ninja and Slang 2026.18.2+. If PATH selects an older Slang, add `-DNOGRAPHICSAPI_SLANGC=/path/to/slangc` when configuring each preset.

```sh
git submodule update --init
cmake --preset Release
./build_run.sh --frames 200
./build_run.sh --frames 200 --mesh-shaders=off
./build_run.sh --model resources/models/Sponza/glTF/Sponza.gltf --frames 200
```

Cube is the default. [Sponza is optional](../resources/models/README.md). The runner uses Release and enables Metal validation. Set `MTL_HUD_ENABLED=0` to hide the HUD.

## Iteration

The last configured Ninja preset selects `build/active` for clangd, tidy and shader compilation. Override it with `./scripts/tidy.sh -p build/Debug src/main.cpp` or `TVOX_BUILD_DIR=build/Debug`.

With shared SDL, CMake looks for `ld64.mold` or `mold-macho` in `build/tools` and PATH. Use `-DTVOX_MOLD_MACHO=/path/to/ld64.mold` to select a Mach-O build explicitly. Static SDL and machines without mold use Apple’s linker.

## Shaders

Run `./scripts/compile-shaders.sh` to compile dirty stages only. Pass a build directory to target another preset. Restart the app to load the new libraries.

[PR 23](https://github.com/sebbbi/NoGraphicsAPI/pull/23) is applied to a build-tree copy of the NoGraphicsAPI shader include. Remove the [patch](../cmake/nographicsapi-pr23.patch) when updating to a revision that includes the fix.
