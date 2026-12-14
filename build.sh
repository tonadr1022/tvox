#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
preset="${TVOX_BUILD_CONFIG:-Debug}"
jobs=
print_product=0

usage() {
  printf 'Usage: %s [--preset NAME] [--jobs COUNT] [--print-product]\n' "${0##*/}"
}

while (($#)); do
  case "$1" in
    --preset) preset="${2:?--preset requires a name}"; shift 2 ;;
    --jobs) jobs="${2:?--jobs requires a count}"; shift 2 ;;
    --print-product) print_product=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
  esac
done

if [[ -n "$jobs" && ! "$jobs" =~ ^[1-9][0-9]*$ ]]; then
  printf '%s\n' '--jobs must be a positive integer' >&2
  exit 2
fi

cd "$root"
build_dir="$root/build/$preset"
product="$build_dir/src/tvox"
command=(cmake --build "$build_dir")
if [[ "$preset" == Xcode ]]; then
  config="${TVOX_XCODE_CONFIG:-Debug}"
  command+=(--config "$config")
  product="$build_dir/src/$config/tvox"
fi

build_native() {
  if [[ ! -f "$build_dir/CMakeCache.txt" || "$preset" == Distribution ]]; then
    cmake --preset "$preset"
  elif [[ "$preset" == Xcode ]]; then
    # Open a fresh target graph after CMake regenerates the Xcode project.
    "${command[@]}" --target ZERO_CHECK
  fi

  if [[ -n "$jobs" ]]; then
    command+=(--parallel "$jobs")
  fi
  "${command[@]}" --target tvox

  if [[ "$preset" != Distribution && -f "$build_dir/compile_commands.json" ]]; then
    ln -sfn "$build_dir" "$root/build/active"
  fi
}

if ((print_product)); then
  build_native >&2
  if [[ "$(uname -s)" == Darwin ]]; then
    product+=.app
  fi
  printf '%s\n' "$product"
else
  build_native
fi
