#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
identity=-

usage() {
  printf 'Usage: %s OUTPUT.app [--identity NAME]\n' "${0##*/}"
}

if [[ "${1:-}" == -h || "${1:-}" == --help ]]; then
  usage
  exit 0
fi
case "$#" in
  1) ;;
  3)
    if [[ "$2" != --identity || -z "$3" ]]; then
      usage >&2
      exit 2
    fi
    identity="$3"
    ;;
  *)
    usage >&2
    exit 2
    ;;
esac
output="$1"
if [[ "$(uname -s)" != Darwin ]]; then
  printf '%s\n' 'App bundle packaging requires macOS' >&2
  exit 1
fi
if [[ "$output" != /* ]]; then
  output="$PWD/$output"
fi
if [[ "$output" != *.app || -e "$output" || -L "$output" ]]; then
  printf 'Package output must be a new .app path: %s\n' "$output" >&2
  exit 1
fi

generation="$("$root/scripts/compile-shaders.sh")"
product="$("$root/build.sh" --preset Distribution --print-product)"
parent="$(dirname "$output")"
mkdir -p "$parent"
scratch="$(mktemp -d "$parent/.tvox-package.XXXXXX")"
trap 'rm -rf -- "$scratch"' EXIT
staged="$scratch/${output##*/}"

ditto "$product" "$staged"
shaders="$staged/Contents/Resources/shaders"
rm -rf -- "$shaders"
ditto "$generation" "$shaders"

sign=(codesign --force --sign "$identity")
if [[ "$identity" != - ]]; then
  sign+=(--options runtime --timestamp)
fi
for library in "$staged/Contents/Frameworks/"*.dylib; do
  if [[ -f "$library" && ! -L "$library" ]]; then
    "${sign[@]}" "$library"
  fi
done
"${sign[@]}" "$staged"
codesign --verify --deep --strict "$staged"

if [[ -e "$output" || -L "$output" ]]; then
  printf 'Package output became occupied: %s\n' "$output" >&2
  exit 1
fi
mv -n -- "$staged" "$parent/"
if [[ -e "$staged" ]]; then
  printf 'Package output became occupied: %s\n' "$output" >&2
  exit 1
fi
printf '%s\n' "$output"
