#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
product="$("$root/build.sh" --print-product)"

hud_default=1
use_package_override=0
has_project=0
for arg in "$@"; do
  case "$arg" in
    --frames|--frames=*) hud_default=0 ;;
    --shader-package) use_package_override=1 ;;
    --project) has_project=1 ;;
  esac
done

if ((!use_package_override)); then
  shader_package="$("$root/scripts/compile-shaders.sh")"
  set -- --shader-package "$shader_package" "$@"
fi

if [[ "$(uname -s)" != Darwin ]]; then
  exec "$product" "$@"
fi

# Finder launches do not inherit the shell's working directory.
app_args=()
while (($#)); do
  arg="$1"
  shift
  app_args+=("$arg")
  case "$arg" in
    --project|--shader-package|--model)
      if (($#)) && [[ -n "$1" && "$1" != --* ]]; then
        value="$1"
        shift
        if [[ "$value" != /* ]] && { [[ "$arg" != --model ]] || ((!has_project)); }; then
          value="$PWD/$value"
        fi
        app_args+=("$value")
      fi
      ;;
  esac
done

launch=(open -n -W
  --env MTL_DEBUG_LAYER=1
  --env MTL_SHADER_VALIDATION=0
  --env MTL_LOG_TO_STDERR=1
  --env MTL_SHADER_VALIDATION_GLOBAL_MEMORY=1
  --env "MTL_HUD_ENABLED=${MTL_HUD_ENABLED:-$hud_default}")

if [[ -t 1 && -t 2 ]] && terminal="$(tty 2>/dev/null)"; then
  exec "${launch[@]}" --stdout "$terminal" --stderr "$terminal" "$product" --args "${app_args[@]}"
fi

# LaunchServices takes file paths for output. Replay the logs for redirected callers.
logs="$(mktemp -d)"
trap 'rm -rf -- "$logs"' EXIT
touch "$logs/stdout" "$logs/stderr"
status=0
"${launch[@]}" --stdout "$logs/stdout" --stderr "$logs/stderr" "$product" \
  --args "${app_args[@]}" || status=$?
cat "$logs/stdout"
cat "$logs/stderr" >&2
exit "$status"
