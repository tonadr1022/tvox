#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
product="$("$root/build.sh" --print-product)"

hud_default=1
use_package_override=0
for arg in "$@"; do
  case "$arg" in
    --frames|--frames=*) hud_default=0 ;;
    --shader-package) use_package_override=1 ;;
  esac
done

if ((!use_package_override)) && [[ -z "${TVOX_SHADER_PACKAGE:-}" ]]; then
  TVOX_SHADER_PACKAGE="$("$root/scripts/compile-shaders.sh")"
  export TVOX_SHADER_PACKAGE
fi

if [[ "$product" == *.app ]]; then
  product="$product/Contents/MacOS/tvox"
  export MTL_DEBUG_LAYER="${MTL_DEBUG_LAYER:-1}"
  export MTL_SHADER_VALIDATION="${MTL_SHADER_VALIDATION:-0}"
  export MTL_LOG_TO_STDERR="${MTL_LOG_TO_STDERR:-1}"
  export MTL_SHADER_VALIDATION_GLOBAL_MEMORY="${MTL_SHADER_VALIDATION_GLOBAL_MEMORY:-1}"
  export MTL_HUD_ENABLED="${MTL_HUD_ENABLED:-$hud_default}"
fi

exec "$product" "$@"
