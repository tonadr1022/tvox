#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."

if (($#)); then
	clang-format -i -- "$@"
else
	fd -t f \
		-e c -e cc -e cpp -e cxx \
		-e h -e hh -e hpp -e hxx \
		-e m -e mm \
		. src -X clang-format -i --
fi
