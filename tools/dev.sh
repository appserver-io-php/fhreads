#!/usr/bin/env bash
# Builds the extension on macOS outside of the source tree and tests it.
set -euo pipefail
usage() { cat <<'U'
usage: tools/dev.sh <debug|release> [options] [test paths relative to the project]
  --build             only build, no tests
  --opcache           test with OPcache (opcache.enable_cli=1)
  --jit               test with OPcache and tracing JIT
  --all               test in all three modes one after the other
  -j N                parallel tests (default 12)
  --repeat N          run the suite N times (finds sporadic failures)
  -d key=value        additional ini setting
  --clean             start with an empty build directory
  --run <args...>     build, then run php with the extension loaded
  --ext DIR           use this extension instead of the project
Result: build/ext-<debug|release>/modules/<name>.so. Exit status 0 if all passed.
U
}
root=$(cd "$(dirname "$0")/.." && pwd)
case ${1:-} in debug|release) kind=$1; shift ;; -h|--help) usage; exit ;; *) usage >&2; exit 2 ;; esac
ext=$root modes=() only=0 jobs=12 repeat=1 clean=0 run=0 ini=() paths=()
while [ $# -gt 0 ]; do case $1 in
	--build) only=1 ;;
	--opcache|--jit) modes+=("${1#--}") ;;
	--all) modes=(default opcache jit) ;;
	-j) jobs=$2; shift ;;
	-j*) jobs=${1#-j} ;;
	--repeat) repeat=$2; shift ;;
	-d) ini+=(-d "$2"); shift ;;
	--clean) clean=1 ;;
	--ext) ext=$(cd "$2" && pwd); shift ;;
	--run) run=1; shift; break ;;
	-*) usage >&2; exit 2 ;;
	*) paths+=("${1#"$ext"/}") ;;
esac; shift; done
[ ${#modes[@]} -gt 0 ] || modes=(default)

php=$root/build/php-$kind
name=$(sed -n 's/.*PHP_NEW_EXTENSION([[:space:]]*\[*\([a-z0-9_]*\).*/\1/p' "$ext/config.m4" 2>/dev/null | head -1)
[ -n "$name" ] || { echo "no PHP_NEW_EXTENSION in $ext/config.m4" >&2; exit 2; }
work=$root/build/ext-$kind
[ "$ext" = "$root" ] || work=$work-$name
so=$work/modules/$name.so

build() {
	export PATH=/opt/homebrew/bin:$PATH
	if [ $clean = 1 ]; then rm -rf "$work"; fi
	mkdir -p "$work"
	# No -t: changed files must get a new timestamp, or make would miss them.
	rsync -rc --include='/*.c' --include='/*.h' --include='/*.php' --include='/config.m4' \
		--include='/Makefile.frag' --exclude='/*' "$ext/" "$work/"
	if [ -d "$ext/src" ]; then
		rsync -rc --delete --exclude='*.lo' --exclude='*.o' --exclude='*.dep' --exclude='.libs' "$ext/src/" "$work/src/"
	fi
	cd "$work"
	if [ ! -f Makefile ] || [ config.m4 -nt Makefile ]; then
		local flags="-g -O2"
		[ "$kind" = debug ] && flags="-g -O0"
		{ "$php/bin/phpize" && CFLAGS="$flags -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare" \
			./configure --enable-"$name" --with-php-config="$php/bin/php-config"; } > configure.log 2>&1 \
			|| { tail -30 configure.log; echo "configure failed, see $work/configure.log"; exit 1; } >&2
	fi
	# macOS kills processes that load a signed library whose file was overwritten
	# in place, so let the linker create a new one.
	rm -f "modules/$name."* "$name.la" ".libs/$name."{so,la,lai}
	make -j8 > make.log 2>&1 || { grep -vE '^( cc|cc|/bin/sh) ' make.log | tail -80; exit 1; } >&2
	grep -A4 'warning:' make.log >&2 || true
	"$php/bin/php" -n -d display_startup_errors=1 -d extension="$so" -r "exit(extension_loaded('$name') ? 0 : 1);" >&2 \
		|| { echo "ERROR: $so does not load" >&2; exit 1; }
}

# Several calls at the same time are fine: builds wait for each other, and every
# test run has its own copy of the library and the tests.
if [ -n "${FH_LOCKED:-}" ]; then
	build
	exit
else
	mkdir -p "$root/build"
	args=("$kind" --build --ext "$ext"); [ $clean = 1 ] && args+=(--clean)
	FH_LOCKED=1 lockf -k "$work.lock" "$0" "${args[@]}" || exit 1
fi
if [ $only = 1 ]; then echo "$so"; exit; fi
if [ $run = 1 ]; then exec "$php/bin/php" -n -d extension="$so" ${ini[@]+"${ini[@]}"} "$@"; fi

[ ${#paths[@]} -gt 0 ] || paths=(tests)
mkdir -p "$work/runs"
find "$work/runs" -mindepth 1 -maxdepth 1 -mtime +1 -exec rm -rf {} +
status=0
for mode in "${modes[@]}"; do
	case $mode in
		default) extra=() ;;
		opcache) extra=(-d opcache.enable_cli=1 -d opcache.file_update_protection=0) ;;
		jit) extra=(-d opcache.enable_cli=1 -d opcache.file_update_protection=0 -d opcache.jit=tracing -d opcache.jit_buffer_size=64M) ;;
	esac
	dir=$work/runs/$mode-$$
	failed=0
	mkdir -p "$dir"
	cp "$so" "$dir/"; cp -R "$ext/tests" "$dir/tests"
	export FH_README=$ext/README.md # tests/features/readme.phpt runs it
	for ((i = 1; i <= repeat; i++)); do
		echo "=== $kind, $mode$([ "$repeat" -gt 1 ] && echo ", run $i" || true)"
		(cd "$dir" && TEST_PHP_EXECUTABLE=$php/bin/php NO_INTERACTION=1 "$php/bin/php" -n "$root/php-src/run-tests.php" \
			-q --no-color --no-progress -j"$jobs" -g FAIL,BORK,LEAK,XLEAK --show-diff \
			-d extension="$dir/$name.so" ${extra[@]+"${extra[@]}"} ${ini[@]+"${ini[@]}"} "${paths[@]}") > "$dir/log" 2>&1 || failed=1
		# Without the environment listing and the repeated separators.
		if grep -q '^Number of tests' "$dir/log"; then
			sed -n '/^Running selected/,$p' "$dir/log" \
				| sed -E '/^(=+|-+)?$/d; /^(Running selected|Spawning|Time taken|Tests warned)/d'
		else
			cat "$dir/log"; failed=1
		fi
	done
	if [ $failed = 0 ]; then rm -rf "$dir"; else echo "outputs and diffs: $dir/tests"; status=1; fi
done
exit $status
