# Stage shaders as engine assets

The app loads cooked shaders from its `shaders/` resource directory, alongside the `project/` resources. The build stages the generation returned by the cooker. The CLI, debugger launch configuration, and `App` carry no shader override. Distribution signs the same resource layout used by development builds.

- Remove F5 reload and the renderer state and pipeline replacement code it requires. The iteration loop is edit, build, and restart. The cooker still reuses cached compilation jobs.
- Keep the manifest and compiled libraries behind the runtime shader loader. The renderer owns pipeline definitions and loads its shaders during initialization.
- Reference Slang modules and entry points next to their pipeline definitions. The runtime reports missing references and stage mismatches during renderer initialization.
- Verify a bounded development launch, a shader-only recook, a missing resource diagnostic, and a signed distribution launch outside the checkout.
