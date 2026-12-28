#!/usr/bin/env bash
# Builds the PHP image if it is missing, then the extension against it.
set -euo pipefail
usage() { cat >&2 <<'U'
usage: tools/linux/build.sh <debug|asan|tsan> [--image] [--image-only] [--clean] [--ext DIR]
  --image       rebuild the PHP image even if it exists
  --image-only  only (re)build the image
  --clean       drop the extension's object files first
  --ext DIR     build this extension instead of the project
U
}
. "$(dirname "$0")/lib.sh"
check_variant "${1:-}"; shift
ext=$root clean=0 only=0
while [ $# -gt 0 ]; do case $1 in
	--image) build_image ;;
	--image-only) build_image; only=1 ;;
	--clean) clean=1 ;;
	--ext) ext=$(cd "$2" && pwd); shift ;;
	*) usage; exit 2 ;;
esac; shift; done
[ $only = 1 ] && exit 0
ensure_image
in_container "$ext" -e FH_CLEAN=$clean -- build
