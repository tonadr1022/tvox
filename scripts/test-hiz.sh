#!/usr/bin/env bash
# Compare steady-state scene depth against a render with occlusion disabled.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

binary="$(./build.sh --preset "${TVOX_BUILD_CONFIG:-Release}" --print-product)"
if [[ "$binary" == *.app ]]; then
  binary="$binary/Contents/MacOS/tvox"
fi

scratch="$(mktemp -d "${TMPDIR:-/tmp}/tvox-hiz.XXXXXX")"
trap 'rm -rf "$scratch"' EXIT
if (($# == 0)); then
  set -- 1920x1080 2560x1440 3840x2160 1919x1079
fi

for extent in "$@"; do
  # Frame one seeds history. Subsequent frames exercise primary culling and retest.
  args=(--headless --benchmark --extent "$extent" --frames 8)
  "$binary" "${args[@]}" --no-hiz --capture-depth "$scratch/reference.pfm"
  "$binary" "${args[@]}" --capture-depth "$scratch/culled.pfm"
  [[ -s "$scratch/reference.pfm" && -s "$scratch/culled.pfm" ]]
  if ! cmp "$scratch/reference.pfm" "$scratch/culled.pfm"; then
    echo "Hi-Z changed scene depth at $extent" >&2
    exit 1
  fi
  rm "$scratch/reference.pfm" "$scratch/culled.pfm"
  echo "Hi-Z depth matched at $extent"
done
