#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

config="${TVOX_BUILD_CONFIG:-Release}"
build_dir="$root/build/$config"

if [[ ! -f "$build_dir/CMakeCache.txt" ]]; then
	(cd "$root" && cmake --preset "$config")
fi

cmake --build "$build_dir" --target tvox

ln -sfnh "$build_dir" "$root/build/active"

export MTL_DEBUG_LAYER=1
export MTL_SHADER_VALIDATION=0
export MTL_LOG_TO_STDERR=1

# Bounded smoke runs keep validation enabled without loading the HUD runtime.
hud_default=1
for arg in "$@"; do
	case "$arg" in
	--frames | --frames=*)
		hud_default=0
		break
		;;
	esac
done
export MTL_HUD_ENABLED="${MTL_HUD_ENABLED:-$hud_default}"
export MTL_SHADER_VALIDATION_GLOBAL_MEMORY=1

executable="$build_dir/src/tvox"

if [[ $(uname -s) == Darwin ]]; then
	open_args=(-n -W)
	if terminal="$(tty 2>/dev/null)"; then
		open_args+=(--stdout "$terminal" --stderr "$terminal")
	fi
	exec open "${open_args[@]}" "$executable.app" --args "$@"
fi

exec "$executable" "$@"
