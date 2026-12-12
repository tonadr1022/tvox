#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'HELP'
Usage: ./scripts/pr-comments.sh [--all] [--json] [PR-number]

List unresolved inline review threads and replies for the current branch.
  --all    Include resolved threads.
  --json   Emit a JSON array with thread IDs, comment URLs and original bodies.
  -h       Show this help.
HELP
}

cd "$(dirname "${BASH_SOURCE[0]}")/.."
all=false
json=false
number=
for arg in "$@"; do
  case "$arg" in
    --all) all=true ;;
    --json) json=true ;;
    -h|--help) usage; exit 0 ;;
    *)
      if [[ -n "$number" || ! "$arg" =~ ^[1-9][0-9]*$ ]]; then
        usage >&2
        exit 2
      fi
      number=$arg
      ;;
  esac
done

for tool in gh jq; do
  command -v "$tool" >/dev/null || { echo "$tool is required" >&2; exit 1; }
done

if [[ -z "$number" ]]; then
  # Keep gh's polling hint out of the output, but preserve lookup errors.
  errors=$(mktemp)
  trap 'rm "$errors"' EXIT
  if ! number=$(gh pr view --json number --jq .number 2>"$errors"); then
    cat "$errors" >&2
    exit 1
  fi
fi

threads='
query($owner: String!, $repo: String!, $number: Int!, $endCursor: String) {
  repository(owner: $owner, name: $repo) {
    pullRequest(number: $number) {
      reviewThreads(first: 100, after: $endCursor) {
        pageInfo { hasNextPage endCursor }
        nodes {
          id path line originalLine isResolved isOutdated
          comments(first: 100) {
            totalCount
            nodes { author { login } body url }
          }
        }
      }
    }
  }
}'

# gh follows one cursor at a time. Only re-query unusually long threads.
replies='
query($id: ID!, $endCursor: String) {
  node(id: $id) {
    ... on PullRequestReviewThread {
      comments(first: 100, after: $endCursor) {
        pageInfo { hasNextPage endCursor }
        nodes { author { login } body url }
      }
    }
  }
}'

list_threads() {
  gh api graphql --paginate -F owner='{owner}' -F repo='{repo}' -F number="$number" -f query="$threads" |
    jq -r --argjson all "$all" '
      .data.repository.pullRequest.reviewThreads.nodes[]
      | select($all or (.isResolved | not))
      | if .comments.totalCount > (.comments.nodes | length)
        then .id, (del(.comments) | tojson)
        else "-", (.comments = .comments.nodes | tojson)
        end' |
    while IFS= read -r id && IFS= read -r thread; do
      if [[ "$id" == "-" ]]; then
        printf '%s\n' "$thread"
      else
        gh api graphql --paginate -f id="$id" -f query="$replies" |
          jq -sc --argjson thread "$thread" '$thread + {comments: [.[].data.node.comments.nodes[]]}'
      fi
    done
}

if [[ "$json" == true ]]; then
  list_threads | jq -s .
else
  list_threads | jq -r '
    "\(.path):\(.line // .originalLine // "-")"
    + (if .isOutdated then " [outdated]" else "" end)
    + (if .isResolved then " [resolved]" else "" end)
    + " " + ([.comments[] | "@\(.author.login // "deleted") \(.body | gsub("\\s+"; " "))"] | join(" | "))'
fi
