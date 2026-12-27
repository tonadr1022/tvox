# What

New engine: renderer backend/RHI, to be voxel engine with physics etc in the future

## Principles

- Extensible, modular code, no shortcuts
- Each feature needs to be well thought out and clean code

## Structure

src/ -> contains source code
resources/ -> shaders, models, shader_cache, etc.

## Agent checks

- Run `./build_run.sh --frames 200` for a bounded smoke run.
- Run `./scripts/format.sh <files>` and `./scripts/tidy.sh <files>` on edited C/C++ files.
- Install optional pre-commit hooks with `./scripts/install-hooks.sh`; stage formatter changes before committing.
- On macOS, capture a `.gputrace` with `./scripts/capture-gpu.sh` and inspect/profile it with `gpudebug` (see `man gpudebug`; reuse `-s <id>` across queries or `--oneshot` for single queries).

## Keep context small

- For inline PR feedback, use `gh api graphql --paginate` with a minimal `reviewThreads` query. Include replies and check for additional pages. For full reviews, also check `gh pr view --json comments,reviews`.
- Cache results locally during the task. Use `jq` to print only unresolved paths, lines and comment text by default. Refresh when checking for changes or verifying resolutions.
- Use `rg` and targeted line ranges to inspect relevant code. Capture long build and test logs locally and show only failures and concise summaries.
