#!/usr/bin/env bash
set -euo pipefail

if [[ "$(uname -s)" != Darwin ]]; then
  printf 'capture-gpu.sh is only supported on macOS\n' >&2
  exit 1
fi

if ! command -v gpucapture >/dev/null 2>&1; then
  printf 'gpucapture not found (requires Xcode command-line tools)\n' >&2
  exit 1
fi

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
output="$root/build/captures/tvox.gputrace"
count=1
warmup=5
timeout_s=30
preset="${TVOX_BUILD_CONFIG:-Debug}"
no_build=0
app_args=()

usage() {
  cat <<EOF
Usage: ${0##*/} [options] [-- <tvox args...>]

Capture a Metal .gputrace from tvox on macOS using gpucapture(1).

Options:
  -o, --output PATH   Output .gputrace path (default: build/captures/tvox.gputrace)
  -c, --count N       Number of frames to capture (default: 1)
  --warmup N          Presented frames to wait before capturing (default: 5)
  --timeout SEC       Max seconds to wait for app startup (default: 30)
  --preset NAME       Build preset (default: TVOX_BUILD_CONFIG or Debug)
  --no-build          Skip build.sh and run the existing app bundle
  -h, --help          Show this help
EOF
}

while (($#)); do
  case "$1" in
    -o|--output) output="${2:?--output requires a path}"; shift 2 ;;
    -c|--count) count="${2:?--count requires a positive integer}"; shift 2 ;;
    --warmup) warmup="${2:?--warmup requires a non-negative integer}"; shift 2 ;;
    --timeout) timeout_s="${2:?--timeout requires a positive integer}"; shift 2 ;;
    --preset) preset="${2:?--preset requires a name}"; shift 2 ;;
    --no-build) no_build=1; shift ;;
    -h|--help) usage; exit 0 ;;
    --) shift; app_args+=("$@"); break ;;
    *) app_args+=("$1"); shift ;;
  esac
done

if [[ ! "$count" =~ ^[1-9][0-9]*$ ]]; then
  printf '%s\n' '--count must be a positive integer' >&2
  exit 2
fi
if [[ ! "$warmup" =~ ^[0-9]+$ ]]; then
  printf '%s\n' '--warmup must be a non-negative integer' >&2
  exit 2
fi
if [[ ! "$timeout_s" =~ ^[1-9][0-9]*$ ]]; then
  printf '%s\n' '--timeout must be a positive integer' >&2
  exit 2
fi
if [[ "$output" != *.gputrace ]]; then
  output+=".gputrace"
fi

if ((no_build)); then
  if [[ "$preset" == Xcode ]]; then
    product="$root/build/$preset/src/${TVOX_XCODE_CONFIG:-Debug}/tvox.app"
  else
    product="$root/build/$preset/src/tvox.app"
  fi
else
  product="$("$root/build.sh" --preset "$preset" --print-product)"
fi

binary="$product/Contents/MacOS/tvox"
if [[ ! -x "$binary" ]]; then
  printf 'tvox binary not found at %s\n' "$binary" >&2
  exit 1
fi

mkdir -p "$(dirname "$output")"
rm -rf "$output"

app_log="$(mktemp "${TMPDIR:-/tmp}/tvox-capture.XXXXXX.log")"
pid=""
cleanup() {
  if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
  fi
  rm -f "$app_log"
}
trap cleanup EXIT

(
  cd "$root"
  export MTL_CAPTURE_ENABLED=1
  export MTL_DEBUG_LAYER="${MTL_DEBUG_LAYER:-0}"
  export MTL_SHADER_VALIDATION="${MTL_SHADER_VALIDATION:-0}"
  export MTL_HUD_ENABLED=0
  exec "$binary" ${app_args[@]+"${app_args[@]}"}
) >"$app_log" 2>&1 &
pid=$!

deadline=$((SECONDS + timeout_s))
ready=0
while ((SECONDS < deadline)); do
  if ! kill -0 "$pid" 2>/dev/null; then
    printf 'tvox exited before capture could start:\n' >&2
    cat "$app_log" >&2
    exit 1
  fi
  boundaries="$(gpucapture boundaries --pid "$pid" 2>/dev/null || true)"
  layer_count="$(awk '$2 == "Layer" { print $NF; exit }' <<<"$boundaries")"
  if [[ -n "$layer_count" && "$layer_count" =~ ^[0-9]+$ ]] && ((layer_count >= warmup)); then
    ready=1
    break
  fi
  sleep 0.2
done

if ((!ready)); then
  printf 'Timed out after %ss waiting for tvox to present %s warmup frame(s).\n' "$timeout_s" "$warmup" >&2
  cat "$app_log" >&2
  exit 1
fi

gpucapture start --pid "$pid" --count "$count" --output "$output"
printf 'Saved GPU trace: %s\n' "$output"
