#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"

if ! command -v clang-tidy >/dev/null 2>&1; then
  echo "clang-tidy is required" >&2
  exit 127
fi

build_dir="${TVOX_BUILD_DIR:-build/active}"
if [[ "${1:-}" == "-p" ]]; then
  build_dir="${2:?usage: scripts/tidy.sh [-p build-dir] [files...]}"
  shift 2
fi
if [[ ! -f "$build_dir/compile_commands.json" ]]; then
  echo "$build_dir/compile_commands.json is missing; configure the project first" >&2
  exit 1
fi

# pre-commit passes the staged paths. Only an explicit no-argument run scans src.
files=()
shared_headers=()
for file in "$@"; do
  case "$file" in
    resources/shaders/passes/*.h|*/resources/shaders/passes/*.h) shared_headers+=("$file") ;;
    *.c|*.cc|*.cpp|*.cxx|*.m|*.mm|*.h|*.hh|*.hpp|*.hxx) files+=("$file") ;;
    *) echo "unsupported clang-tidy input: $file" >&2; exit 2 ;;
  esac
done
if (( $# == 0 )); then
  while IFS= read -r -d '' file; do
    files+=("$file")
  done < <(find src -type f \( -name '*.c' -o -name '*.cc' -o -name '*.cpp' -o -name '*.cxx' \
    -o -name '*.m' -o -name '*.mm' \) -print0)
fi

# Keep the commit gate focused. The editor uses the broader .clang-tidy policy.
checks='-*,bugprone-inc-dec-in-conditions,modernize-use-constexpr,readability-braces-around-statements,readability-identifier-naming'
options=(--quiet --checks="$checks" --header-filter="^$repo_root/src/.*")
if (( ${#files[@]} )); then
  clang-tidy -p "$build_dir" "${options[@]}" "${files[@]}"
fi
if (( ${#shared_headers[@]} )); then
  # The compile database infers C flags from SDL for .h files shared with Slang.
  clang-tidy "${options[@]}" "${shared_headers[@]}" -- -x c++-header -std=c++23 \
    -Ithird_party/NoGraphicsAPI/include -Ithird_party/NoGraphicsAPI/utility/include
fi
