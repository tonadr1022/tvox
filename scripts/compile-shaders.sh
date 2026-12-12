#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
build_dir="${1:-${TVOX_BUILD_DIR:-build/active}}"
if [[ ! -f "$build_dir/CMakeCache.txt" ]]; then
  echo "Configure a build first with cmake --preset <name>" >&2
  exit 1
fi
cmake --build "$build_dir" --target tvox_shaders
