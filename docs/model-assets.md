# Model assets and scene instances

1. **Persistent asset identity.** Store a stable ID in a `.meta` sidecar next to each source asset. Index IDs to paths under the configured asset roots. Moving a source and its sidecar together within those roots preserves references. Report missing and duplicate IDs with the relevant scene or asset paths.

2. **Typed loading and caching.** Resolve a model ID through the asset manager to an owning `Ref<ModelAsset>`. Keep the ID on the asset. Use a weak cache keyed by ID so callers share the same live model and the cache allows release. Publish the model after import and upload succeed. A later request can retry a failed load.

3. **Scene storage.** Use a human-editable scene format that records the model ID and placement transform for each instance. On load, resolve each distinct model once and store its strong ref in a per-scene model table. Each in-memory placement stores a table index and its own transform. Save the persistent ID from the referenced model.

4. **Shared model data.** Load static glTF models synchronously for the first version. Share geometry, materials, textures, and model-space mesh node transforms across placements. Upload GPU model data once per residency. Adding or moving a placement updates instance data without re-uploading the shared model data.

5. **Rendering and culling.** Build draw instances for each placement across all referenced models. Combine each placement transform with the model-space transform of each mesh node. Keep the draw and culling data in terms of transforms, mesh indices, and GPU resource locations. Hold strong refs in the scene's model table to avoid per-instance ref-count operations in frame processing.

6. **GPU lifetime.** Dropping the last strong ref makes the model eligible for release. The renderer queues its GPU resources for retirement and reclaims allocations and descriptor slots only after the submission that last used them completes.

7. **Extension points.** Keep asset ID resolution, model import, and GPU upload distinct. Additional asset types can reuse the identity and cache rules. A future cooked model loader can supply the same model data to the upload path.

8. **Acceptance checks.** Load a scene with repeated tree and rock placements and verify one upload per live model and the correct transforms in all active render paths. Move a source and its sidecar together and reopen the scene without editing it. Verify missing and duplicate ID diagnostics, retry after a failed load, and safe retirement when the last scene releases a model while rendering is in flight.

## .meta

Cube.gltf.meta
Cube.gltf

```yaml
# .meta:
- guid: 1234
```
