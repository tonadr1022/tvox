# NoGraphicsAPI migration hiccups

1. Renderer.cpp and Renderer.hpp had uncommitted ImGui work including an undefined DrawDebugWindow call. Preserve the event hooks and implement the frame lifecycle.
2. The local petafab ref lagged upstream. Pin the remote SHA and apply only PR 23's shader diff to avoid the documentation conflict.
3. PATH selects Slang 2026.17, below the Metal minimum of 2026.18.2. Configure with the installed 2026.22.1 executable explicitly.
4. The renderer ignored the mesh CLI switch and hardcoded a personal Sponza path. Use Cube by default and pass scene and mode through.
5. The old frame wait skipped the first slot reuse and resize wrote the color descriptor twice. Wait per slot and reuse a fixed scene color slot.
6. The tidy script uses build/compile_commands.json while presets generate build/<preset>/compile_commands.json. Point it at the active build.
7. NoGraphicsAPI uses Vulkan screen coordinates on Metal and requires 16-byte root strides. Flip projection and UI Y, pad roots and assert sizes.
8. NoGraphicsAPI has no generateMipmaps command. Build RGBA8 levels in place and stage each through the splitting texture uploader.
9. The original ImGui path assumed 1x scale and repacked indices. Use framebuffer scale, native index widths and vertex offsets.
10. Initial build caught stale App initialization and a missing texture_upload.hpp include. The splitting upload function is separate from UploadQueue.
11. git apply returned success inside the build tree but skipped PR 23 under the enclosing repository. Use patch -p1 and check the resulting shader hash.
12. Metal HUD prints duplicate metric and menu warnings. The linker also reports duplicate libc++ flags.
13. The original patch included a whitespace-only context line flagged by git diff --check. Regenerate with one context line and verify the same patched hash.
14. The old glTF importer unpacked indices inside an assertion and narrowed offsets before validation. Unpack unconditionally and check 32-bit ranges.
15. Old roadmap links pointed into deleted renderer and shader directories. Refresh them alongside the migration.
16. FetchContent made patching convenient but bypassed the repo’s submodule workflow. Pin petafab as a gitlink and patch a build-tree shader copy.
17. The GitHub CLI is missing and Git has SSH push access but no HTTPS credentials. Use GitHub’s browser UI for the draft PR.
18. Both .clang-tidy and scripts/tidy.sh excluded the braces check. Enabling it directly reproduced the mesh loop diagnostic.
19. Slang rejects C-style const pointers. Use Ptr<T, Access.Read> in Slang and const T* in C++ for the shared scene roots.
