# Hi-Z Occlusion Culling & Padded POT Depth Pyramid

This document explains the two-phase GPU occlusion culling pipeline, the padded power-of-two (POT) Hi-Z depth pyramid, and the math behind conservative sphere-to-Hi-Z testing.

> Tip for Neovim: place the cursor on any `path:line` reference and press `gF` to jump directly to that file and line.

---

## 1. Frame Pipeline (Two-Phase Occlusion Culling)

Each frame runs a two-phase cull/draw sequence so previously visible occluders populate the depth buffer first, and newly disoccluded meshlets are recovered in the same frame without popping.

```text
  [prev frame] previous_hiz_
         │
         ▼
  1. cull_primary   (frustum + test against previous_hiz_)
         │             ├── visible  ──► visible_draws
         │             └── occluded ──► deferred_draws
         ▼
  2. draw_primary   (clear color/depth, render visible_draws)
         ▼
  3. hiz            (build depth pyramid from current depth buffer)
         ▼
  4. cull_retest    (retest deferred_draws against current_hiz)
         │             └── now visible ──► visible_draws
         ▼
  5. draw_retest    (load color/depth, render recovered meshlets)
         ▼
  6. hiz_final      (rebuild depth pyramid for next frame's previous_hiz_)
```

- Pass orchestration: [src/graphics/Renderer.cpp:710](../src/graphics/Renderer.cpp#L710-L767)
- Cull shaders (`cs_cull_primary`, `cs_cull_retest`): [resources/shaders/passes/meshlet_cull.slang:92](../resources/shaders/passes/meshlet_cull.slang#L92-L196)
- Depth pyramid build (`build_depth_pyramid`): [src/graphics/Renderer.cpp:801](../src/graphics/Renderer.cpp#L801-L837)

On the first frame (or immediately after resize, when `previous_hiz_.mip_count == 0`), `has_hiz_history` is `false`, so `cull_primary` skips the Hi-Z test and only passes 1–3 run to seed `previous_hiz_` for the next frame ([src/graphics/Renderer.cpp:649](../src/graphics/Renderer.cpp#L649-L654)).

---

## 2. Padded Power-of-Two Depth Pyramid

### Allocation

Given a viewport of size `(W, H)`, mip 0 of the Hi-Z pyramid is sized to half resolution rounded **up** to the next power of two:

```text
pyramid_extent = (bit_ceil(max(1, (W + 1) / 2)),
                  bit_ceil(max(1, (H + 1) / 2)))
```

- Allocation & per-mip descriptors: [src/graphics/Renderer.cpp:300](../src/graphics/Renderer.cpp#L300-L343)

Example at `3456 × 2102`:
- Active half-res region in mip 0: `1728 × 1051`
- Allocated mip 0 texture: `2048 × 2048` (`12` mips down to `1 × 1`)
- Remaining texels (`x >= 1728` or `y >= 1051`) are padding.

### Why Padding Eliminates Special-Case Shaders

If the full `[0, 1]` viewport were stretched onto a `1024 × 1024` or `2048 × 2048` texture, the mip-0 scale factor would be fractional (e.g. `3456 / 2048 = 1.6875`), so each mip-0 texel would overlap a variable `2×2`–`3×2` footprint of source pixels. That requires a separate conservative resampling loop and bloats the depth bounds because adjacent footprints overlap.

With a padded POT pyramid, **every level (including mip 0) is an exact non-overlapping 2×2 reduction** handled by a single compute shader:

- Single shader (`cs_main`): [resources/shaders/passes/depth_reduce.slang:10](../resources/shaders/passes/depth_reduce.slang#L10-L21)
- Root struct (`DepthReducePassRoot`): [resources/shaders/passes/depth_reduce_shared.h:8](../resources/shaders/passes/depth_reduce_shared.h#L8-L14)
- Dispatch loop: [src/graphics/Renderer.cpp:801](../src/graphics/Renderer.cpp#L801-L837)

For destination texel `coord = (x, y)`:

```text
uv = (2 * coord + 1) / source_extent
depth = max(Gather(SAMPLER_NEAREST_CLAMP, uv))
```

1. **Exact 2×2 alignment**: `(2x + 1, 2y + 1)` sits on the exact boundary between source texels `(2x, 2y)`, `(2x+1, 2y)`, `(2x, 2y+1)`, and `(2x+1, 2y+1)`. A single `Gather` fetches all four in one instruction.
2. **Standard Z conservatism**: The renderer uses standard depth (`CompareOp::less`, near = `0.0`, far = `1.0`), so taking `max` stores the **farthest** (most conservative) depth in each 2×2 quad.
3. **Odd dimensions & padding**: `SAMPLER_NEAREST_CLAMP` clamps out-of-bounds taps to the viewport edge pixel. Because `max(valid_depths, edge_depth) >= valid_depths`, repeated edge values in the padding region never decrease any coarse-mip maximum and remain 100% conservative.

### Mapping Screen UVs into the Active Sub-Rect

Because the viewport `[0, W) × [0, H)` maps onto `[0, W / 2) × [0, H / 2)` inside `pyramid_extent`, screen UVs in `[0, 1]` are scaled by:

```text
uv_scale = (W / (2 * pyramid_extent.x),
            H / (2 * pyramid_extent.y))
```

- Computed on CPU (`make_hiz_cull_params`): [src/graphics/Renderer.cpp:786](../src/graphics/Renderer.cpp#L786-L799)
- Passed via `HiZCullParams`: [resources/shaders/passes/meshlet_cull_shared.h:23](../resources/shaders/passes/meshlet_cull_shared.h#L23-L32)
- Applied in `is_sphere_occluded`: [resources/shaders/passes/meshlet_cull.slang:61](../resources/shaders/passes/meshlet_cull.slang#L61-L68)

At `3456 × 2102` with `pyramid_extent = 2048 × 2048`, `uv_scale = (0.84375, 0.51318)`.

---

## 3. Conservative Sphere-to-Hi-Z Math

Implemented in `is_sphere_occluded`: [resources/shaders/passes/meshlet_cull.slang:36](../resources/shaders/passes/meshlet_cull.slang#L36-L90).

### 3.1 View-Space Bounding Sphere & Near-Plane Guard

Each meshlet's world bounding sphere `(c_w, r)` is transformed into the Hi-Z camera's view space (right-handed, camera looking down `-Z`):

```text
c = (x, y, z_v) = mul(hiz.view, float4(c_w, 1)).xyz
view_depth = -z_v
near_depth = view_depth - r
```

If `near_depth <= near_plane`, the sphere intersects or lies behind the near plane and is conservatively treated as visible ([resources/shaders/passes/meshlet_cull.slang:40](../resources/shaders/passes/meshlet_cull.slang#L40-L46)).

### 3.2 Analytic Screen-Space AABB of a Perspective-Projected Sphere

Projecting a sphere's 8 box corners is loose; instead, we project the **exact silhouette tangent points** independently in the `XZ` and `YZ` planes (Mara & McGuire / Lengyel).

In the `XZ` plane, a circle at `(x, d)` with radius `r` (where `d = view_depth > r`) has two tangent rays from the origin. The tangent slopes `t = X / Z` satisfy the quadratic:

```text
(d^2 - r^2) * t^2 - 2 * x * d * t + (x^2 - r^2) = 0
```

Solving for `t`:

```text
denom  = d^2 - r^2 = (d - r) * (d + r)
spread = r * sqrt(x^2 + d^2 - r^2) = r * sqrt(x^2 + denom)
t_min, t_max = (x * d ± spread) / denom
```

Applying the projection scale `P_00` (and `P_11` for `y`, which already encodes Y-down NDC to texture rows) and converting NDC `[-1, 1]` to UV `[0, 1]`:

```text
scale = (P_00, P_11) * (0.5 / denom)
uv_a  = (c.xy * d - spread) * scale + 0.5
uv_b  = (c.xy * d + spread) * scale + 0.5
uv_min = saturate(min(uv_a, uv_b))
uv_max = saturate(max(uv_a, uv_b))
```

- Implementation: [resources/shaders/passes/meshlet_cull.slang:48](../resources/shaders/passes/meshlet_cull.slang#L48-L59)

### 3.3 Mip Selection & 2×2 Texel Footprint

Map `[uv_min, uv_max]` into the active sub-rect of mip 0:

```text
hiz_uv_min = uv_min * uv_scale
hiz_uv_max = uv_max * uv_scale
footprint  = (hiz_uv_max - hiz_uv_min) * pyramid_extent
mip        = min(ceil(log2(max(footprint.x, footprint.y, 1.0))), mip_count - 1)
```

At this `mip`, the sphere's projected width and height are each at most `1.0` texel, so it spans at most `2 × 2` texels. If a boundary lands on an exact integer texel coordinate and rounds `texel_max - texel_min` to `2`, bumping `mip` by `1` and right-shifting `texel_min`/`texel_max` by `1` (exact because `pyramid_extent` is a power of two) guarantees a `≤ 2 × 2` footprint ([resources/shaders/passes/meshlet_cull.slang:61](../resources/shaders/passes/meshlet_cull.slang#L61-L75)).

### 3.4 Conservative Depth Comparison

The closest point on the sphere to the camera is at view-space depth `near_depth = d - r`. Under the standard perspective projection matrix (`z_ndc = (-P_22 * d + P_23) / d`? Here `z_v = -d`, so `z_clip = P_22 * (-d) + P_23` and `w_clip = d`):

```text
sphere_min_depth = -P_22 + P_23 / near_depth
```

We sample the `1×1` or `2×2` texels at `(texel_min..texel_max, mip)` and take their maximum `hiz_max_depth`. The sphere is occluded iff its **nearest** point is strictly farther than the **farthest** depth stored anywhere under its footprint (plus a small `depth_bias = 1.2e-7` for float rounding near `1.0`):

```text
occluded  <=>  sphere_min_depth > hiz_max_depth + depth_bias
```

- Implementation: [resources/shaders/passes/meshlet_cull.slang:77](../resources/shaders/passes/meshlet_cull.slang#L77-L90)

---

## 4. Benchmark Comparison (600 Frames, `3456 × 2102`)

Measured with `MTL_DEBUG_LAYER=0 ./build_run.sh --benchmark --frames 600` (frames 50–600, `n = 551`).

### Total GPU Frame Time (pass timestamps disabled)

| Variant | Shaders | Mip 0 Size | Primary Tris | Median GPU | Mean GPU |
|---|---:|---|---:|---:|---:|
| **Padded POT (current)** | **1** | `2048×2048` (`1728×1051` active) | `35,540,605` | **11.59 ms** | 11.81 ms |
| Old 3-shader (1024 cap) | 3 | `1024×1024` (stretched) | `38,111,344` | 11.75 ms | 11.79 ms |
| Old 3-shader (2048 cap) | 3 | `2048×2048` (stretched) | `37,581,112` | 12.08 ms | 12.08 ms |

### Per-Pass Median GPU Time (pass timestamps enabled)

| Pass | Old 1024 (3 shaders) | Old 2048 (3 shaders) | Padded POT (1 shader) |
|---|---:|---:|---:|
| `hiz` | `0.0765 ms` | `0.3053 ms` | `0.2168 ms` |
| `hiz_final` | `0.0767 ms` | `0.3043 ms` | `0.2172 ms` |
| **`hiz + hiz_final`** | **`0.1545 ms`** | **`0.6107 ms`** | **`0.4355 ms`** |
| `cull_primary` | `0.8666 ms` | `0.8820 ms` | `0.8758 ms` |
| **`draw_primary`** | **`9.9836 ms`** | **`10.0719 ms`** | **`9.3740 ms`** |
| `cull_retest` | `0.4592 ms` | `0.4637 ms` | `0.4646 ms` |
| `draw_retest` | `0.0208 ms` | `0.0210 ms` | `0.0209 ms` |
| **Total `frame`** | **`12.0653 ms`** | **`12.5690 ms`** | **`11.6634 ms`** |

Key observation:
- At the same `2048×2048` size, the single `Gather` shader cuts `hiz + hiz_final` by **29%** (`0.436 ms` vs `0.611 ms`).
- Compared to the old `1024×1024` pyramid, building `2048×2048` costs `+0.281 ms` in `hiz + hiz_final`, but avoiding `cs_resample`'s overlapping footprints culls **2.57M more triangles** and cuts `draw_primary` by **`0.610 ms`**, resulting in a net faster frame with 1 shader instead of 3.
