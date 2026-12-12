# TVox on macOS

Use macOS 26 or later with Metal 4, Xcode and its Metal toolchain, CMake 4.1+, Ninja, patch and Slang 2026.18.2+. Tested with an M4 Pro, Xcode and macOS SDK 27.2, CMake 4.1.2, Ninja 1.13.1 and Slang 2026.22.1.

```sh
git submodule update --init
slangc -version
cmake --preset Release
./build_run.sh --frames 200
./build_run.sh --frames 200 --mesh-shaders=off
```

If PATH finds an older Slang, configure with `cmake --preset Release -DNOGRAPHICSAPI_SLANGC=/absolute/path/to/slangc`. CMake caches this choice per build directory. The NoGraphicsAPI submodule pins the [petafab source](https://github.com/sebbbi/NoGraphicsAPI/tree/ee7545df613e9337c67088e2d2c7f3dd6c4f198e). CMake applies the Metal shader change from [PR 23](https://github.com/sebbbi/NoGraphicsAPI/pull/23) to a build-tree copy, leaving the submodule clean. When updating [the dependency](third_party/CMakeLists.txt), check whether upstream has merged the fix and remove the patch once it lands.

The runner enables Metal validation and the HUD. Set `MTL_HUD_ENABLED=0` to hide the HUD. Cube and task/mesh are the defaults. The startup log reports the selected pipeline. Use right mouse and WASD to navigate. For [Sponza](resources/models/README.md), run the following from the repo root after downloading the asset.

```sh
./build_run.sh --scene resources/models/Sponza/glTF/Sponza.gltf --frames 200
```

The importer expects indexed glTF triangles and external RGBA-decodable base color textures. The CPU builds mip levels at startup. Both the default Cube and compiled shader paths are fixed at configure time, so reconfigure if you move the build.

## Shaders

Run `cmake --build build/Release --target tvox_shaders` to compile only shaders. [Shaders.cmake](src/Shaders.cmake) declares stages and generates their C++ artifact paths and entry points. NoGraphicsAPI runs slangc and the Metal tools. Ninja tracks compiler commands, Slang depfiles and the slangc executable. Rebuild and restart after shader edits. Use a clean build after replacing the Apple toolchain in place.

For a dependency check, touch `resources/shaders/passes/instance_data_shared.h` and build the shader target twice. The first build should compile the two indexed and three mesh stages. The second should do no work.
