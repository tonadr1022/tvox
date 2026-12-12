#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [[ ! -f "$root/build/Release/CMakeCache.txt" ]]; then
  (cd "$root" && cmake --preset Release)
fi
cmake --build "$root/build/Release" --target tvox

export MTL_DEBUG_LAYER=1
export MTL_SHADER_VALIDATION=1
export MTL_LOG_TO_STDERR=1
# Bounded smoke runs keep validation enabled without loading the HUD runtime.
hud_default=1
for arg in "$@"; do
  case "$arg" in
    --frames|--frames=*) hud_default=0; break ;;
  esac
done
export MTL_HUD_ENABLED="${MTL_HUD_ENABLED:-$hud_default}"
export MTL_SHADER_VALIDATION_GLOBAL_MEMORY=1
exec "$root/build/Release/src/tvox" "$@"
