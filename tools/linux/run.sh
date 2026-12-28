#!/usr/bin/env bash
# Runs php (or any command) in the container with the extension loaded:
#   tools/linux/run.sh tsan tests/foo.php        paths are relative to the project
#   tools/linux/run.sh debug gdb --args php tests/foo.php
set -euo pipefail
usage() { echo "usage: tools/linux/run.sh <debug|asan|tsan> [--ext DIR] <php args... | gdb|strace|bash|php ...>" >&2; }
. "$(dirname "$0")/lib.sh"
check_variant "${1:-}"; shift
ext=$root
if [ "${1:-}" = --ext ]; then ext=$(cd "$2" && pwd); shift 2; fi
[ $# -gt 0 ] || { usage; exit 2; }
ensure_image
tty=(-i); [ -t 0 ] && [ -t 1 ] && tty=(-it)
in_container "$ext" "${tty[@]}" -e FH_NOISE="${FH_NOISE:-0}" -- run "$@"
