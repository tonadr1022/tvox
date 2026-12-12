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

## Pull request reviews

- Start with `./scripts/pr-comments.sh` for compact, unresolved inline threads and replies on the current branch. Requires authenticated `gh` and `jq`.
- Pass a PR number to select another PR. Use `--all` to include resolved threads and `--json` for thread IDs, exact text and comment URLs. Filter locally with `jq` before printing.
- For a full review, also check PR conversation and review summaries with `gh pr view --json comments,reviews --jq '(.comments[], .reviews[]) | select(.body != "") | .body'`. These are separate from inline threads.
