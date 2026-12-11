# Tvox renderer roadmap

Build a GPU-driven triangle renderer on the M4 Pro, then scale it to geometry and textures larger than the resident memory budget. Add a small ray-traced reference early. The end milestone is a saved, editable scene with streamed triangle geometry, animated props, voxel chunks, and shared lighting.

## Implementation order

The geometry sequence is **measurable baseline → GPU-driven forward meshlets → two-pass Hi-Z → resident cluster LOD → streamed virtual geometry**. Keep forward shading throughout. Develop the shared forward material path alongside Hi-Z. Conventional RT can start with a standalone hit test after the baseline, and texture streaming can start once forward materials expose texture demand. Use the texture residency work to inform geometry paging.

Rigid animation can start with the GPU scene, and a one-chunk voxel experiment can start once forward depth and materials are available. Cluster RT requires ordinary RT, virtual geometry, and access to a Vulkan system that exposes the NVIDIA extension. [Visibility-buffer rendering](#optional-visibility-buffer-experiment) is a later profiling decision.

The [infrastructure backlog](#renderer-infrastructure-backlog) identifies what to build for the baseline, what each feature needs, and what to defer until a capture shows a bottleneck.

### First three implementation tickets

1. Restore the smoke build and add one scene selector plus deterministic replay. Use Cube for bring-up and Sponza for regression captures.
2. Expose indexed and existing mesh paths as explicit modes. Add a dense instancing fixture and print per-pass timing and baseline input sizes. Use identical camera matrices and render resolution.
3. Prove a tiny compute-generated indirect mesh dispatch on Metal with zero, one and several survivors. Check the resource barrier in a GPU capture, then wire it into the existing forward meshlet path with frustum-only culling.

### What to record for each phase

Use a one-page lab note with a diagram, derivation or invariant, a prediction, a falsifying case, and before/after results on the same camera route. Read the paper first, implement a small oracle from your own notes, then compare it against the production reference. Ask Codex to review the derivation and investigate mismatches after you can explain the pass in a GPU capture.

## Phase 0 · Restore a measurable baseline

**Prerequisites.** Start here.

**Understand.** Trace the frame from CPU submission to GPU completion. Explain when uploaded data becomes visible, when a descriptor or buffer can be reused, and why pass timings, frame GPU time, and present cadence can differ.

**Prove it in isolation.** Capture the indexed and task/mesh paths at the same resolution and camera pose. Validate one deliberately expanded GPU workload in Xcode and against RHI counters before trusting the timing overlay.

### Integrate

- Restore the 200-frame smoke run. The pinned meshoptimizer submodule is now initialized. Compilation is currently blocked by missing Scene/SceneNode types and Renderer debug UI methods. Then make the checked-in Cube selectable alongside Sponza and add a fixed-timestep camera replay.
- Record GPU milliseconds per pass, CPU submission time, visible work counts and memory. Add explicit mode switches and debug views. Agree on scene-specific budgets after collecting baseline timings on the M4 Pro.
- Keep passes explicit. Add RHI features as a pass needs them, including subresource views, indirect argument consumption, timestamps and barriers. Consider pass dependency tracking when repeated lifetime and barrier bookkeeping warrants it.

**Done when.** A clean build completes the 200-frame smoke run. A pinned camera replay produces comparable images, counters and median/p95 timings for indexed and mesh rendering. Capture tool and renderer timings have a documented interpretation.

### Read

- [Apple Metal feature tables](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf)
- [Apple WWDC25 · Explore Metal 4 games](https://developer.apple.com/videos/play/wwdc2025/254/)

## Phase 1 · Make meshlet submission GPU-driven

**Prerequisites.** Phase 0.

**Understand.** Explain cluster size versus vertex reuse, occupancy and culling efficiency. Derive conservative sphere and normal-cone tests, including the effect of nonuniform or mirrored transforms and double-sided materials.

**Prove it in isolation.** Compare the existing task shader against compute culling plus indirect mesh dispatch, holding geometry and shading constant. Sweep meshlet sizes and test dense instancing as well as tiny and heavily culled workloads.

### Integrate

- Introduce persistent mesh, instance and material IDs in the GPU scene. Separate immutable mesh data from per-frame transforms. Make instance culling feed meshlet expansion and compaction on GPU.
- Define bounded candidate and survivor lists and an indirect dispatch from each list. Instrument overflows and handle them explicitly. Keep task and indexed baselines so every change can be checked against the same scene.
- Keep forward fragment shading identical across submission modes. Add cone culling where it is conservative. Measure fill, duplication, visible triangles, cull cost and submission cost before choosing a meshlet layout. Keep a source-triangle mapping where debug and material parity need it.

**Done when.** A CPU reference validates GPU survivors. Instancing scales without recreating the startup CPU-expanded candidate list. Indexed, task and indirect mesh paths agree on opaque surfaces across mirrored, nonuniform and double-sided fixtures.

### Read

- [Khronos mesh shader culling sample](https://docs.vulkan.org/samples/latest/samples/extensions/mesh_shader_culling/README.html)
- [Apple Metal feature tables](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf)
- [meshoptimizer · clusterlod.h](https://github.com/zeux/meshoptimizer/blob/master/demo/clusterlod.h)

## Phase 2 · Build the shared forward material path

**Prerequisites.** Phase 0 and a shared mesh, instance and material layout from Phase 1. Can run alongside Phase 3.

**Understand.** Trace glTF material inputs from color-space decoding through tangent-space normal mapping, direct PBR lighting, HDR and tone mapping. Explain how implicit fragment derivatives drive mip selection, and how depth and current/previous transforms are used to produce surface inputs for later effects.

**Prove it in isolation.** Render one glTF material fixture through indexed and meshlet paths with the same light and camera. Inspect base color, normal, roughness, texture mip and depth independently. Include mirrored UVs, a two-sided surface and cutout coverage.

### Integrate

- Share material and light evaluation across indexed and meshlet raster paths. Add normals, tangents, metallic/roughness, emissive, HDR and tone mapping in small steps. Keep texture color space explicit in import and binding.
- Rasterize opaque and masked geometry with depth writes and evaluate alpha coverage consistently. Render blended geometry in a forward pass after opaque geometry.
- Expose sampled depth and the minimal extra outputs each consumer needs. An inline shadow query can use interpolated world position and normal. A compute effect can reconstruct positions from depth and read a compact normal or motion target when it needs one.

**Done when.** Indexed and meshlet output match within a documented tolerance on the same fixture. Debug views show material inputs and mip selection, and a downstream pass can consume depth without depending on the geometry submission mode.

### Read

- [Khronos glTF 2.0 specification](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)

## Phase 3 · Recover disocclusion with two-pass Hi-Z

**Prerequisites.** Phase 1 and sampleable depth with per-mip HZB views and synchronization. The existing simple forward shader is enough to start.

**Understand.** Derive the conservative reduction and query for tvox's current depth convention. In conventional depth cleared to 1, the pyramid stores the farthest depth via max reduction. Explain how coverage, projection, mip footprint and history camera affect validity.

**Prove it in isolation.** Prototype a CPU or tiny GPU pyramid. Make a camera turn reveal geometry behind a wall, then test a moving occluder, a camera cut, resize, odd image dimensions, a near-plane crossing and tiny holes.

### Integrate

- Pass A tests bounds against the previous frame's final HZB using matching history-space projection. Forward-shade its survivors into the current color and depth targets, then build a current HZB from that depth.
- Pass B retests the occlusion-rejected list against the current HZB. Load the same color and depth attachments, forward-shade the recovered geometry and build the final HZB for the next frame. Preserve depth ordering across both passes, bypass uncertain tests and reset invalid history deliberately.
- Add culling off, history-only, and two-pass modes. Visualize occlusion reasons, tested HZB mip and pass-B recoveries. Track instance and meshlet counts as well as reduction cost and total GPU time.

**Done when.** The two-pass path matches unculled depth and visible surface coverage across the scripted replay, allowing equally deep coplanar surfaces. The stress scene demonstrates the tradeoff between HZB work and raster work.

### Read

- [Solis · Main raster, HZB, recovery raster and final HZB](/Users/tony/personal/Solis/Engine/src/Renderers/OpaqueGeometryPass.cpp:59)
- [Epic SIGGRAPH · Nanite deep dive](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf#page=75)

## Phase 4A · Ship a conventional ray tracing path

**Prerequisites.** Phase 0 for standalone hit tests. Integrated shadows need forward material evaluation and surface position and normal from Phase 2. Can run alongside Phases 3 and 4B.

**Understand.** Explain primitive and instance acceleration structures, scratch and build lifetimes, build versus refit versus compaction, any-hit versus closest-hit, robust ray origins and instance/primitive hit mapping.

**Prove it in isolation.** First make a tiny primary-ray hit-ID, distance and normal image on Metal. Match a CPU intersection reference using mirrored instances, moving transforms and a near-contact fixture.

### Integrate

- Use conventional triangle BLAS/TLAS equivalents and an inline query in compute. Verify Slang to Metal on the actual pinned compiler and make capability checks explicit. Time builds separately from dispatch.
- Make hard direct shadows the first integrated effect. Check short rays and thin blockers. Follow with an accumulation path tracer on a small material-compatible scene using explicit light sampling and MIS as it grows.
- Use the reference tracer for soft shadows, reflections and GI comparisons. Add glossy reflections after hit material evaluation, ray-footprint policy and usable temporal validation. Keep off-camera casters and reflectors in the traceable scene.

**Done when.** The hybrid view has reproducible hard shadows, and a fixed-camera Cornell-style scene converges in the reference tracer. Build cost, traversal cost and memory are independently observable.

### Read

- [Apple WWDC23 · Your guide to Metal ray tracing](https://developer.apple.com/videos/play/wwdc2023/10128/)
- [PBRT · A Simple Path Tracer](https://www.pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/A_Simple_Path_Tracer)
- [PBRT · A Better Path Tracer](https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/A_Better_Path_Tracer)

## Phase 4B · Stream texture detail within a budget

**Prerequisites.** Phase 0 timing and Phase 2 forward material bindings. Start with CPU mip-demand estimates. Forward fragment derivatives can drive later GPU feedback. Can run alongside Phase 4A.

**Understand.** Distinguish sampled LOD from physical allocation. Derive a desired mip from the footprint and explain how feedback latency, filtering, compression and residency affect it.

**Prove it in isolation.** Use a textured fly-through and a deliberately small memory budget. Color desired and resident mip separately. Teleport and throttle uploads to expose starvation and feedback oscillation.

### Integrate

- Cook independent compressed mip payloads with a level index, for example KTX2. Start with CPU estimates and pinned coarse mips. Use smaller physical allocations with generation-safe descriptor replacement or a measured sparse-mapping path to reclaim memory.
- Add GPU feedback using the desired footprint before applying the resident-mip clamp. Prioritize promotions with hysteresis and limit I/O, decode and upload work per frame. Retire replaced storage after GPU completion.
- Try tile-granular residency if whole-mip promotions still waste significant memory. Measure mip tails, seams and anisotropy on the chosen hardware implementation.

**Done when.** A scene larger than the texture budget remains fully shaded, maintains a bounded physical footprint including in-flight allocations and recovers detail after a teleport. Plot bytes, request-to-visible latency and p95/p99 frame time.

### Read

- [Khronos KTX2 file specification](https://registry.khronos.org/KTX/specs/2.0/ktxspec.v2.html)
- [Apple · Dynamically adjusting texture level of detail](https://developer.apple.com/documentation/metal/dynamically-adjusting-texture-level-of-detail)
- [Apple · Streaming large images with sparse textures](https://developer.apple.com/documentation/metal/streaming-large-images-with-metal-sparse-textures)

## Phase 5 · Build and stream continuous cluster LOD

**Prerequisites.** Phase 3 for the integrated geometry path. The fully resident cook and draw milestone can start with Phase 1. Apply the residency lessons from Phase 4B when adding geometry paging.

**Understand.** Explain simplify-and-recluster groups, shared-boundary preservation, conservative bounds and monotonic group error. Derive a screen-space threshold in pixels and describe what makes a mixed-resolution cut fully cover the model.

**Prove it in isolation.** Cook one dense static prop with `clusterlod.h`. Build a CPU viewer or validator for adjacent groups, seams and projected error. Force random missing groups and prove that a resident ancestor covers each region exactly once.

### Integrate

- Use meshoptimizer as the offline builder. Tvox's current pin predates the `clusterlod.h` example, so verify the dependency upgrade separately against the meshlet baseline. Store versioned group metadata, error bounds and page spans. Start fully resident, then compare CPU and GPU selected cuts before adding paging.
- Feed the selected resident clusters into the same forward meshlet path used for single-LOD geometry. Compare the fully resident cut with the source mesh on silhouettes, UV seams and material boundaries before enabling paging.
- Pin a coarse root representation. Publish a refinement only when its required group data is uploaded and visible. Budget the physical pool, throttle feedback and uploads, and defer reclamation past all frame references.
- Profile compressed data and subpixel raster costs once the streamed forward path works. Evaluate compute raster separately if small triangles dominate.

**Done when.** A world much larger than the geometry budget stays crack-free through high-speed motion and forced eviction. Record disk bytes, resident bytes, screen error, request latency, visible triangles and p95 frame time on a fixed route.

### Read

- [Epic SIGGRAPH · Nanite deep dive](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf#page=75)
- [meshoptimizer · clusterlod.h](https://github.com/zeux/meshoptimizer/blob/master/demo/clusterlod.h)
- [Kapoulkine · Billions of triangles in minutes](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- [Kapoulkine · Billions of triangles redux (2026)](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- [NVIDIA · vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)

## Phase 6 · Support motion and deformation

**Prerequisites.** Rigid transforms fit Phase 1. Skeletal and RT integration follow Phases 2 and 4A.

**Understand.** Explain glTF node animation, joint palettes and inverse bind matrices, previous-frame vertex positions and conservative animated bounds. Understand why refit quality may degrade as poses change.

**Prove it in isolation.** Render one rigid animated object and one skinned glTF asset. Compare CPU skinning to a compute skin cache and inspect motion vectors with the camera fixed and moving.

### Integrate

- Add animation clip evaluation and previous transforms and use a GPU skin cache to share positions across forward raster and RT. Start skinned geometry on ordinary indexed or meshlet LODs with conservative bounds.
- Feed updated data to BLAS refits or rebuilds as appropriate. Make temporal history reject newly revealed regions and resets during cuts, pause/seek and discontinuous animation.
- Revisit deforming cluster LOD only after static streaming works and common animated scenes expose a cost worth addressing.

**Done when.** Moving and skinned objects match across render paths, cast stable shadows and survive animation seeks without stale skin data or motion vectors. Refit/rebuild cost and bounds false positives are measured.

### Read

- [Khronos glTF 2.0 specification](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)
- [Apple WWDC23 · Your guide to Metal ray tracing](https://developer.apple.com/videos/play/wwdc2023/10128/)

## Phase 7 · Add real-time indirect light

**Prerequisites.** Phase 4A reference tracer and Phase 6 motion data for dynamic comparisons.

**Understand.** Separate diffuse indirect irradiance, specular transport and many-light direct sampling. Explain the probe visibility moments, Chebyshev weighting, hysteresis, and the tradeoff between light leaking and overly dark interpolation.

**Prove it in isolation.** Evaluate a single-bounce diffuse RT reference. Compare a small DDGI grid in a Cornell-style room and a thin-walled two-room fixture. Move a light or emissive and track convergence, leakage and temporal lag.

### Integrate

- Start with a bounded world-space DDGI grid and a per-frame ray/update budget. Add classification or relocation when probe debug views reveal failure. Add filtered reflections separately with normal, roughness and disocclusion guides.
- Compare Lumen-style screen traces plus a surface or radiance cache if probe placement and coarse interpolation become the limiting factor. Study ReSTIR DI for many lights, and ReSTIR GI/PT or radiance caching for higher quality under a low ray budget.

**Done when.** Dynamic diffuse bounce and glossy reflections can each be measured independently. Compare to fixed-camera reference images and inspect error, lag, leaking and flicker on camera and light-motion replays.

### Read

- [Majercik et al. · Dynamic Diffuse Global Illumination](https://jcgt.org/published/0008/02/01/)
- [Majercik et al. · Scaling Probe-Based GI for Production](https://arxiv.org/abs/2009.10796)
- [Epic · Lumen technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine)
- [Bitterli et al. · ReSTIR Direct Lighting](https://research.nvidia.com/labs/rtr/publication/bitterli2020spatiotemporal/)
- [Lin et al. · Foundations of ReSTIR and ReSTIR PT](https://research.nvidia.com/labs/rtr/publication/lin2022generalized/)
- [Hedstrom et al. · Stochastic Pairwise MIS (2026)](https://research.nvidia.com/labs/rtr/publication/hedstrom2026stochastic/)
- [NVIDIA · RTXGI radiance caches](https://github.com/NVIDIA-RTX/RTXGI)

## Phase 8 · Evaluate streamed cluster ray tracing

**Prerequisites.** Phases 4A and 5, plus a Vulkan system with the required NVIDIA feature.

**Understand.** Distinguish a cooked cluster hierarchy from cluster acceleration structures (CLAS). Explain how GPU-driven builds assemble reusable CLAS into a BLAS, how instance structures reference those BLAS, and why a ray's LOD demand may differ from the camera's.

**Prove it in isolation.** On supported hardware, run the NVIDIA sample fully resident first, then enable streaming. Compare conventional triangle BLAS against CLAS with the same selected geometry, then compare proxy versus streamed cluster LOD at comparable quality.

### Integrate

- Validate baseline Vulkan triangle AS and mesh/compute paths before exposing an optional cluster feature. Keep ordinary triangle geometry or explicit proxies on Metal and feature-limited Vulkan.
- Experiment with raster-oriented versus RT-oriented cluster construction. Handle off-screen caster and reflector demand with a conservative coarse fallback first. Add hit-based streaming, reuse and partitioned TLAS only where measurements justify them.
- Treat acceleration-structure residency, geometry residency and transient build scratch as separately accounted costs with coordinated lifetimes.

**Done when.** A measured build/trace/memory/quality comparison establishes when CLAS pays off. The test includes moving viewpoints, off-camera ray hits and limited residency. NVIDIA hardware availability is an explicit gate.

### Read

- [Khronos · Vulkan ray tracing guide](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html)
- [Khronos · VK_NV_cluster_acceleration_structure](https://docs.vulkan.org/features/latest/features/proposals/VK_NV_cluster_acceleration_structure.html)
- [meshoptimizer · clusterlod.h](https://github.com/zeux/meshoptimizer/blob/master/demo/clusterlod.h)
- [NVIDIA · vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- [Kapoulkine · Billions of triangles redux (2026)](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- [NVIDIA · RTX Mega Geometry SDK](https://github.com/NVIDIA-RTX/RTXMG)

## Phase V · Prove the triangle and voxel scene

**Prerequisites.** Start a one-chunk experiment when forward shading and scene depth are available. Integrate after Phase 5, with lighting from Phase 4A or 7.

**Understand.** Derive DDA traversal, chunk entry/exit, empty-space skipping and ray/grid boundary rules. Compare edit cost and cache behavior of DDA against greedy-meshed chunks; define how each representation contributes depth, materials and shadows.

**Prove it in isolation.** Walk rays manually through a small grid with ties and zero direction components. Then compare editable chunks meshed into triangles against a compute DDA renderer using identical camera and edit traces.

### Integrate

- Start with chunk coordinates, occupancy/material data and a simple scene manifest that can place mesh assets, voxel chunks, cameras and lights. Keep world data authoritative and make GPU representations rebuildable from edits.
- Use a greedy mesh as the control and share forward materials, depth and lighting. Test compute DDA separately, bounding its rays by existing triangle depth. Evaluate procedural RT AABBs with custom intersection only where the backend supports the needed path.
- Measure chunk rebuild/upload latency, DDA steps, fill rate, memory and mixed-scene shadow behavior. Add sparse bricks or GPU-generated chunk meshes after the measured workload gives a reason.

**Done when.** One saved scene loads with editable voxel chunks, a streamed triangle landmark, animated props and shared lighting. Each representation has a reproducible performance and edit-latency comparison.

### Read

- [Amanatides and Woo · A Fast Voxel Traversal Algorithm](https://www.eecs.yorku.ca/~amana/research/grid.pdf)
- [Apple WWDC23 · Your guide to Metal ray tracing](https://developer.apple.com/videos/play/wwdc2023/10128/)
- [Khronos · Vulkan ray tracing guide](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html)

## Optional visibility buffer experiment

**When to revisit.** Establish the forward virtual geometry baseline first. Reopen this if repeated captures identify expensive opaque material overdraw, bandwidth from writing and reloading surface targets, or a concrete need to combine hardware and software raster into a single depth and primitive result. Use a depth-only prepass plus forward shading as an additional control when overdraw is the bottleneck.

**Prototype.** Use one dense opaque scene. Store an integer visible work ID and local triangle index with a background sentinel. Resolve against the same frame's stable work table. Derive perspective-correct barycentrics and explicit texture gradients, then compare color and mip selection against forward shading across clipped triangles, thin triangles and UV seams. Add masked coverage only if the measured workload needs it.

**Decision.** Compare total GPU frame time, including attachment stores and reloads, geometry fetches, material resolve, and any normal or motion targets still required. Record median and p95 at fixed resolution on the M4 Pro for both a dense stress scene and a representative scene. Adopt it for the workload where the benefit survives the full-frame comparison and output remains correct. **Read** [Burns and Hunt · The Visibility Buffer](https://www.jcgt.org/published/0002/02/04/), [Epic · Nanite visibility raster](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf#page=24), [Guerrilla · Selective deferred texturing in Horizon Forbidden West](https://www.guerrilla-games.com/read/adventures-with-deferred-texturing-in-horizon-forbidden-west), and [Apple · Tile-based deferred rendering](https://developer.apple.com/documentation/Metal/tailor-your-apps-for-apple-gpus-and-tile-based-deferred-rendering). The local [WebGPU visibility pass and resolve](/Users/tony/personal/webgpu-virtual-mesh/ARCHITECTURE.md:90) give a second implementation to compare.

## Renderer infrastructure backlog

Start with build reproducibility, frame ownership, and GPU measurement. Land the items in the order a feature needs them and give each its own small fixture. Use the Metal backend to validate the first implementation.

### P0 · Reproducible builds and runs

- **Repair the clean build.** Reconcile the Scene and debug UI declarations and call sites. Make the checked-in Cube the smoke asset and accept an external scene path for Sponza. Resolve assets and shader roots independent of the launch directory. Exercise indexed and mesh modes explicitly through the existing CLI as part of smoke coverage. [App entry point](src/main.cpp) · [Renderer setup](src/graphics/Renderer.cpp)
- **Make dependency initialization repeatable.** Document the required Xcode, CMake, Ninja and SDK versions and the exact top-level submodule checkout plus selective Slang external initialization. Check the bootstrap from a clean clone and give missing dependencies actionable errors. Review SSH-only submodule URLs if unattended clones need public read access. [Submodules](.gitmodules) · [Slang external setup](third_party/init_slang_externals.sh)
- **Make the runner preset-aware.** Add matching build and test presets to the existing configure presets. Keep compilation, application launch, and validation settings separately reproducible. Reserve a validated smoke preset and an optimized profiling preset with symbols and validation disabled. Preserve the existing `./build_run.sh --frames 200` entry point. [Tvox presets](CMakePresets.json) · [Current runner](build_run.sh) · [CMake presets](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html)
- **Keep tools independently buildable.** Use target-scoped includes and options. Stabilize the existing shader compiler library as a usable tool target. Split CPU-only asset, scene and math code out when the cooker or CTest needs it. Gate Objective-C++ and Metal libraries to the Apple backend when the Vulkan slice begins. [Tvox build targets](src/CMakeLists.txt) · [NoGraphicsAPI build setup](/Users/tony/clone/NoGraphicsAPI/docs/building.md)
- **Establish CI tiers.** Run clean configure/build, format checks and CPU tests on general runners. Preserve `compile_commands.json` for tidy and editor tooling. Use an opt-in Metal runner for image captures and the 200-frame smoke. Upload logs and image diffs on failure. Use the existing ASan/UBSan preset for CPU lifetime bugs. Keep timing regression alerts on stable hardware and a fixed scene. [CMake compilation database](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html) · [Tvox presets](CMakePresets.json)

### P0 · Profiling, capture and regression

- **Add GPU debug labels before counters.** Label command buffers, passes, resources and queues in captures. Make indexed, task/mesh and indirect mesh modes explicit. Put culling toggles, freeze camera/history, and one-frame capture in the debug UI or CLI so experiments can be reproduced. [Apple programmatic GPU captures](https://developer.apple.com/documentation/xcode/capturing-a-metal-workload-programmatically)
- **Measure GPU time with a frame-owned query ring.** Reserve begin/end samples per named pass and queue. Resolve and read back only after its submission completes. Report unsupported, unavailable and incomplete samples explicitly. Start with whole-frame and encoder-boundary timings, then test finer-grained samples on a workload whose GPU cost you can deliberately increase. Normalize Vulkan query ticks using device timestamp properties when that backend arrives. [NoGraphicsAPI Metal timestamp repro](/Users/tony/clone/NoGraphicsAPI/docs/repro-metal-render-timestamps.md) · [Vulkan timestamp query sample](https://docs.vulkan.org/samples/latest/samples/api/timestamp_queries/README.html)
- **Separate clocks and counter meanings.** Record CPU frame, submission and wait time, GPU queue spans, and presentation cadence. Compare GPU scopes with an Xcode capture and use the HUD as a separate measurement with its own aggregation and presentation semantics. Read stale frames by frame ID, keep overlapping queue spans visible, and record missing samples instead of treating them as zero. [Apple Metal HUD metrics](https://developer.apple.com/documentation/xcode/understanding-metal-performance-hud-metrics) · [Apple GPU counter statistics](https://developer.apple.com/documentation/xcode/analyzing-apple-gpu-performance-using-counter-statistics)
- **Export comparable benchmark results.** Record revision, hardware, OS/SDK, shader build, resolution, feature toggles, scene hash, seed, frame warmup and replay path. Save per-frame JSON or CSV for CPU/GPU timing, work counts and memory, and summarize median/p95/p99. Benchmark warm and cold asset caches separately. Use a fixed-timestep replay including cuts and resize. [WebGPU renderer benchmark harness](/Users/tony/personal/webgpu-virtual-mesh/bench/run-perf-bench.mjs)
- **Build visual and numeric oracles.** Start with image comparisons that allow documented raster tolerances, CPU tests for culling and asset layouts, and GPU readbacks for one indirect dispatch and one HZB reduction. Add fixtures for zero/overflow work, mirrored instances, odd texture sizes, camera cuts, and a moving occluder. Capture live debug views for meshlet/LOD, HZB, memory and streaming, with heavy instrumentation opt-in. [slang-rhi indirect test](/Users/tony/clone/slang-rhi/tests/test-compute-indirect.cpp) · [slang-rhi barrier test](/Users/tony/clone/slang-rhi/tests/test-buffer-barrier.cpp)

### P0–P1 · Frame ownership and RHI contracts

- **Make a frame context the owner of transient work.** Group command allocators, root-data allocations, transient descriptors, queries, readbacks and completion values by frame slot. Only recycle the slot after its last queue use. Keep previous matrices and HZB tied to the correct frame and reset history on cut, resize and invalid present paths. [Renderer frame loop](src/graphics/Renderer.cpp) · [Metal command pool patterns](/Users/tony/clone/NoGraphicsAPI/docs/metal-support.md)
- **Add fence-based retirement.** Hold old buffers, textures, views, descriptors and pipelines until the last referencing graphics or upload submission completes. Reuse descriptor indices with generation checks for CPU handles. Audit attachment recreation, which currently allocates indices and passes a fixed color attachment to the descriptor writer. Stress resize/minimize/restore and shader reload under frames in flight, and verify that live memory and descriptor counts plateau. [Attachment recreation](src/graphics/Renderer.cpp#L388) · [Metal residency sets](https://developer.apple.com/documentation/Metal/simplifying-gpu-resource-management-with-residency-sets)
- **Define the minimum execution contract.** Extend the encoder with GPU-produced indirect mesh and compute arguments as needed. Specify size, alignment, caps, reset behavior and producer-to-indirect barriers. Treat zero work and overflow as tested cases. Add a capability query and a clear fallback before wiring the feature into the main frame. [Current command encoder](src/graphics/rhi/CmdEncoder.hpp) · [NoGraphicsAPI Metal support](/Users/tony/clone/NoGraphicsAPI/docs/metal-support.md)
- **Make resource usage visible at pass boundaries.** Declare sampled and writable texture views, per-mip depth/HZB accesses, buffer roles, attachment load/store intent, and render/compute/copy/indirect access transitions. Test compute writes read as indirect args, depth writes sampled by compute, and cross-queue uploads read by raster. Start with explicit passes and barriers. [Vulkan synchronization examples](https://docs.vulkan.org/guide/latest/synchronization_examples.html) · [Current Metal barriers](src/graphics/metal/MetalCmdEncoder.cpp)
- **Centralize capability and failure reporting.** Log device plus feature/limit information once. Probe mesh and indirect dispatch, timestamp scope, bindless formats, and later RT and sparse features separately. Make creation and submission errors identify their resource/pass and backend error. Check fallback behavior by forcing features off and keep a short repro for driver-specific failures. [Current device caps](src/graphics/rhi/Device.hpp) · [NoGraphicsAPI driver issue notes](/Users/tony/clone/NoGraphicsAPI/docs/known-driver-issues.md) · [Apple Metal feature tables](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf)

### P1 · GPU scene, upload and memory management

- **Separate asset, scene and frame IDs.** Keep reusable meshes and materials separate from instances, transforms and per-frame visible lists. Give mesh/material/texture objects stable handles across loads and edits, and give visible records a frame-local lifetime. Track dirty instance ranges and preserve previous transforms for motion. Document which indices survive compaction, eviction and reload. [Current GPU scene packing](src/graphics/Renderer.cpp#L121) · [Solis scene model](/Users/tony/personal/Solis/Engine/src/Scene/Scene.h)
- **Define the CPU/GPU data ABI.** Document units, matrix convention, alignment, index widths, sentinel values, count and capacity fields, material ownership and raster-to-RT primitive mapping. Use compile-time size/offset assertions for shared data and targeted Slang reflection or layout tests where appropriate. Validate large counts before narrowing and expose high-water marks for compaction lists. [Tvox meshlet and scene structs](resources/shaders/passes/meshlet_pass_shared.h) · [Slang reflection guide](https://docs.shader-slang.org/en/stable/external/slang/docs/user-guide/09-reflection.html)
- **Turn upload staging into a reusable, budgeted queue.** The current uploader finds space in preallocated batches and submits encoders, and the current flush path leaves staging offsets advanced. Reclaim completed batches using upload completion, enforce copy alignment and destination ranges, support mip/slice and block-compressed pitches, and coalesce copy work where the backend allows. Track pending bytes and age, apply backpressure, and define an oversized-upload path. [Current uploader](src/graphics/util/UploadQueue.cpp)
- **Track physical and logical memory separately.** Meter allocated, resident, uploading and retiring bytes by geometry, textures, frame targets and acceleration structures. Record heap occupancy, descriptor capacity, fragmentation and peak transient scratch. Start with separate arenas for workloads that have demonstrably different lifetimes. Watch temporary duplication during resize, mip promotion and BLAS compaction. [Apple residency sets](https://developer.apple.com/documentation/Metal/simplifying-gpu-resource-management-with-residency-sets) · [WebGPU shared GPU arena](/Users/tony/personal/webgpu-virtual-mesh/src/engine/shared-pool.ts)
- **Make streaming feedback asynchronous and bounded.** Use a readback ring tagged by frame and scene generation, coalesce and prioritize requests, expose overflow, and cap I/O, decode and upload per frame. Publish page-table changes only once copy completion is visible to consumers. Retire old mappings after their last draw or trace. Check forced eviction, a tiny budget, slow I/O, teleports and repeated load/unload. [Solis geometry streaming](/Users/tony/personal/Solis/Engine/src/Rendering/GeometryStreaming.cpp) · [WebGPU feedback ring](/Users/tony/personal/webgpu-virtual-mesh/src/engine/feedback.ts)

### P1 · Asset cooking and shader iteration

- **Separate import, cook and runtime load.** Keep a direct glTF fixture path for debugging. Give cooked assets a schema version, source and settings hash, dependency manifest, and validated counts, offsets and alignment. Make cooking deterministic enough to compare output and invalidate only impacted assets. Store meshlet limits and mappings explicitly so changing the meshoptimizer pin invalidates the right cache. [Current model importer](src/graphics/ModelLoad.cpp) · [Solis mesh serializer](/Users/tony/personal/Solis/Engine/src/Assets/MeshSerializer.cpp) · [meshoptimizer](https://github.com/zeux/meshoptimizer)
- **Make page and mip layout support range reads.** Cook independent mip levels and geometry groups with an index and pinned coarse payloads. Store material/texture dependencies separately from instance placements. Use a small scene manifest with relative asset paths and explicit color-space and sampler metadata. Measure read amplification and decode cost before choosing compression. [KTX2 layout](https://registry.khronos.org/KTX/specs/2.0/ktxspec.v2.html) · [WebGPU cooked formats](/Users/tony/personal/webgpu-virtual-mesh/ARCHITECTURE.md)
- **Harden the existing shader cache.** Keep dependency hashing and add explicit target/profile, compiler options, ABI version and toolchain inputs to the cache key where missing. Verify that a shared-header edit rebuilds dependent variants. Write cache entries so interrupted builds leave recoverable state. Expose compile time, cache misses and diagnostics with entry point, target and variant. [Shader cache implementation](src/graphics/shaders/ShaderCache.cpp) · [Slang compilation guide](https://docs.shader-slang.org/en/latest/external/slang/docs/user-guide/08-compiling.html)
- **Make pipeline reload transactional.** Create a complete replacement pipeline before publishing it at a frame boundary. Preserve the previous working pipeline if compilation or GPU pipeline creation fails, then retire old objects by completion. Reuse the technique registry to define a small permutation set. Add a shader-only cook or compile check to CI before expanding backend or material variants. [Current reload path](src/graphics/Renderer.cpp#L351) · [Technique registry](src/graphics/shaders/TechniqueRegistry.cpp)

### P2 · Expand when the feature or capture warrants it

- **Add a small pass graph when dependencies become hard to audit.** Start with logical resource names, declared reads/writes, imported and temporal resources, computed barriers and a graph dump. Confirm graph-generated ordering on the explicit Hi-Z sequence first. Add transient allocation reuse, aliasing and dead-pass pruning after measuring their value. [Solis frame graph](/Users/tony/personal/Solis/Engine/src/FrameGraph/FrameGraph.cpp) · [Frostbite FrameGraph talk](https://www.gdcvault.com/play/1024612/FrameGraph-A-Retained-Mode-Rendering)
- **Profile parallel recording and async compute.** Separate upload, graphics and compute dependencies so overlap can be measured. Test one candidate such as HZB, skinning or feedback compaction with captures showing both overlap and contention. Keep single-queue regression runs as the control.
- **Bring up a narrow Vulkan slice for cluster RT.** Port a fixture, then compare shader layout, clip/depth conventions, indirect dispatch, sampled depth and ordinary ray-query behavior against Metal. Probe device features independently and keep vendor extensions opt-in. Compare images and GPU lifetimes before running the CLAS benchmark. [NoGraphicsAPI Vulkan support](/Users/tony/clone/NoGraphicsAPI/docs/vulkan-support.md) · [Khronos Vulkan ray tracing guide](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html)
- **Add AS and residency telemetry with their consumers.** Track builds, refits, compaction, peak scratch and live BLAS/TLAS bytes separately from raster data. Evaluate sparse placement, additional queues, descriptor compaction or dedicated pools when working-set and timing captures show a measurable limit. [Apple Metal ray tracing guide](https://developer.apple.com/videos/play/wwdc2023/10128/) · [NVIDIA cluster LOD sample](https://github.com/nvpro-samples/vk_lod_clusters)

## Local reference guide

### Tvox

**Current frame and data flow.** The loader builds meshlets and bounds with meshoptimizer. Renderer::init packs scene tables and expands candidates per instance and meshlet on the CPU. The task shader compacts frustum survivors locally and the mesh fragment shader samples base color. The encoder exposes direct mesh dispatch and a generic barrier. Phase 1 needs an indirect execution path.

- [Renderer.cpp](src/graphics/Renderer.cpp)
- [ModelLoad.cpp](src/graphics/ModelLoad.cpp)
- [meshlet.slang](resources/shaders/passes/meshlet.slang)
- [CmdEncoder.hpp](src/graphics/rhi/CmdEncoder.hpp)

### Solis

**Closest end-to-end reference.** Follow MeshletPass and HiZ for the main/recovery sequence, then MeshletBuilder and GeometryStreaming for cooking and residency. DDGIRenderer, RayTracingScene and PathTracingRenderer show how the ray backend, lighting and accumulated reference image fit together. Use the scene and asset code when the mixed-scene milestone needs a loader and persistent IDs.

- [MeshletPass.cpp](/Users/tony/personal/Solis/Engine/src/Renderers/MeshletPass.cpp)
- [GeometryStreaming.cpp](/Users/tony/personal/Solis/Engine/src/Rendering/GeometryStreaming.cpp)
- [DDGIRenderer.cpp](/Users/tony/personal/Solis/Engine/src/Renderers/DDGIRenderer.cpp)
- [PathTracingRenderer.cpp](/Users/tony/personal/Solis/Engine/src/Renderers/PathTracingRenderer.cpp)

### webgpu-virtual-mesh

**Visibility resolve, group residency and feedback.** Study the visibility IDs, analytical interpolation, compute compaction and governor for streaming. The architecture describes a previous-frame HZB with a single visibility raster pass. Use Solis and Unreal for the separate recovery raster. Study DagResidencyState's coverage invariants before considering its more elaborate eviction policies.

- [ARCHITECTURE.md](/Users/tony/personal/webgpu-virtual-mesh/ARCHITECTURE.md)
- [cull_select.wgsl](/Users/tony/personal/webgpu-virtual-mesh/src/engine/shaders/cull_select.wgsl)
- [dag-residency.ts](/Users/tony/personal/webgpu-virtual-mesh/src/engine/dag-residency.ts)
- [feedback.ts](/Users/tony/personal/webgpu-virtual-mesh/src/engine/feedback.ts)

### Unreal Engine

**Production edge cases and design comparisons.** Read the Nanite deep dive alongside CullRaster and StreamingManager. Follow NaniteShading for material scheduling, NaniteRayTracing for the alternate traceable representation, and LumenScreenProbeGather and LumenRadianceCache for the hybrid GI architecture.

- [NaniteCullRaster.cpp](/Users/tony/clone/UnrealEngine/Engine/Source/Runtime/Renderer/Private/Nanite/NaniteCullRaster.cpp)
- [NaniteStreamingManager.cpp](/Users/tony/clone/UnrealEngine/Engine/Source/Runtime/Engine/Private/Rendering/NaniteStreamingManager.cpp)
- [LumenScreenProbeGather.cpp](/Users/tony/clone/UnrealEngine/Engine/Source/Runtime/Renderer/Private/Lumen/LumenScreenProbeGather.cpp)
- [VirtualTextureSystem.cpp](/Users/tony/clone/UnrealEngine/Engine/Source/Runtime/Renderer/Private/VT/VirtualTextureSystem.cpp)

### NoGraphicsAPI

**Metal/Vulkan RHI patterns and timing validation.** Use the deferred example for render-to-read synchronization and pass structure. The native Metal timestamp repro reports gaps on a specific M3 Max configuration. Reproduce or rule those out on this Mac and cross-check GPU captures before drawing conclusions from counters.

- [deferred_renderer.cpp](/Users/tony/clone/NoGraphicsAPI/examples/deferred_renderer/deferred_renderer.cpp)
- [repro-metal-render-timestamps.md](/Users/tony/clone/NoGraphicsAPI/docs/repro-metal-render-timestamps.md)
- [metal-support.md](/Users/tony/clone/NoGraphicsAPI/docs/metal-support.md)

### slang-rhi

**Capability checks and AS correctness fixtures.** Compare conventional Metal and Vulkan acceleration-structure backends. Use tiny lifetime, hit-mapping and cluster tests as examples of executable capability checks. The local cluster tracing test targets Vulkan, D3D12 and CUDA.

- [metal-acceleration-structure.cpp](/Users/tony/clone/slang-rhi/src/metal/metal-acceleration-structure.cpp)
- [vk-acceleration-structure.cpp](/Users/tony/clone/slang-rhi/src/vulkan/vk-acceleration-structure.cpp)
- [test-acceleration-structure-lifetime.cpp](/Users/tony/clone/slang-rhi/tests/test-acceleration-structure-lifetime.cpp)
- [test-ray-tracing-clusters.cpp](/Users/tony/clone/slang-rhi/tests/test-ray-tracing-clusters.cpp)

## Current research and decision points

### Virtual geometry and cluster RT

Recent meshoptimizer work covers large-scale cooking and packed cluster index data. The updated NVIDIA sample adds hit-driven geometry streaming and partitioned TLAS for different bottlenecks. RTX Mega Geometry 2.0 shows streamed pre-baked triangle clusters in a broader rendering sample. These are useful targets once resident cuts and ordinary RT are measured. The `vk_lod_clusters` sample still loads material textures at initialization.

- [Kapoulkine · Billions of triangles redux (2026)](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- [NVIDIA · vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- [NVIDIA · RTX Mega Geometry SDK](https://github.com/NVIDIA-RTX/RTXMG)
- [Khronos · VK_NV_cluster_acceleration_structure](https://docs.vulkan.org/features/latest/features/proposals/VK_NV_cluster_acceleration_structure.html)

### GI and image stability

Probe GI gives tvox a bounded first diffuse solution. Lumen illustrates a production hybrid of screen traces, fallback tracing and surface caching. ReSTIR DI and PT address sample reuse at low ray counts. Recent work on pairwise MIS improves reuse in disocclusions, a good reason to benchmark moving cameras and animated occluders alongside still images.

- [Majercik et al. · Dynamic Diffuse Global Illumination](https://jcgt.org/published/0008/02/01/)
- [Epic · Lumen technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine)
- [Bitterli et al. · ReSTIR Direct Lighting](https://research.nvidia.com/labs/rtr/publication/bitterli2020spatiotemporal/)
- [Lin et al. · Foundations of ReSTIR and ReSTIR PT](https://research.nvidia.com/labs/rtr/publication/lin2022generalized/)
- [Hedstrom et al. · Stochastic Pairwise MIS (2026)](https://research.nvidia.com/labs/rtr/publication/hedstrom2026stochastic/)

### Additional techniques by trigger

- For scene correctness, add alpha masking, forward transparency, material color-space checks, motion vectors and conservative bounds for animated content.
- For many lights, measure tile or clustered light assignment first, then compare ReSTIR DI if ray budgets dominate.
- For frame stability, add reprojection, history rejection and denoising with matching motion, depth and normal buffers. Measure at native resolution before evaluating temporal upscaling.
- For geometry hotspots, measure material binning, quantization, compression and small-triangle compute raster. Revisit async compute and transient aliasing when GPU captures show where they help.
- For larger non-RT scenes, evaluate cascaded or virtual shadow maps when shadow coverage and cache reuse become central. Add SSAO, volumetrics and decals when a target scene calls for them.
