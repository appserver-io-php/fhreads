#!/usr/bin/env bash
# Builds the extension and runs its phpt tests. Exit status: 0 all passed and
# no sanitizer report, 1 otherwise.
set -euo pipefail
usage() { cat >&2 <<'U'
usage: tools/linux/test.sh <debug|asan|tsan> [options] [test paths relative to the project]
  -j N              parallel tests (default 8)
  --opcache | --jit run with OPcache for the CLI, or additionally the tracing JIT
  --repeat N        run the suite N times (finds sporadic failures)
  --engine-noise    tsan: do not apply suppressions.tsan
  --save DIR        keep the raw sanitizer reports, one file per test process
  -d key=value      additional ini setting
  --ext DIR         test this extension instead of the project
U
}
. "$(dirname "$0")/lib.sh"
check_variant "${1:-}"; shift
ext=$root jobs=8 mode=default repeat=1 noise=0 save=() ini=() paths=()
while [ $# -gt 0 ]; do case $1 in
	-j) jobs=$2; shift ;;
	-j*) jobs=${1#-j} ;;
	--opcache) mode=opcache ;;
	--jit) mode=jit ;;
	--repeat) repeat=$2; shift ;;
	--engine-noise) noise=1 ;;
	--save) mkdir -p "$2"; save=(-v "$(cd "$2" && pwd):/tmp/san"); shift ;;
	-d) ini+=(-d "$2"); shift ;;
	--ext) ext=$(cd "$2" && pwd); shift ;;
	-*) usage; exit 2 ;;
	*) paths+=("${1#"$ext"/}") ;;
esac; shift; done
ensure_image
in_container "$ext" -e FH_JOBS="$jobs" -e FH_MODE=$mode -e FH_REPEAT="$repeat" -e FH_NOISE=$noise \
	${save[@]+"${save[@]}"} -- test ${ini[@]+"${ini[@]}"} -- ${paths[@]+"${paths[@]}"}
