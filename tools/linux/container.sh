#!/usr/bin/env bash
# Runs inside the container, see lib.sh for the mounts. Commands: build, test, run.
set -euo pipefail
. /etc/fh-ext.env
CFLAGS+=" -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare"
cmd=$1; shift

name=$(sed -n 's/.*PHP_NEW_EXTENSION([[:space:]]*\[*\([a-z0-9_]*\).*/\1/p' /ext/config.m4 | head -1)
[ -n "$name" ] || { echo "no PHP_NEW_EXTENSION in config.m4" >&2; exit 2; }
work=/work/$name

export UBSAN_OPTIONS="print_stacktrace=1"
export ASAN_OPTIONS="detect_stack_use_after_return=0:strict_init_order=1"
export LSAN_OPTIONS="suppressions=/usr/src/php-src/.github/lsan-suppressions.txt:print_suppressions=0"
TSAN_OPTIONS="history_size=5:second_deadlock_stack=1:exitcode=0"
[ "${FH_NOISE:-0}" = 1 ] || TSAN_OPTIONS+=":suppressions=/project/tools/linux/suppressions.tsan:print_suppressions=0"
export TSAN_OPTIONS

build() {
	mkdir -p "$work"
	# Several containers may share the volume. No -t for rsync: a changed file
	# must get a new timestamp, or make would not see that it changed.
	exec 9>"$work.lock"; flock 9
	[ "${FH_CLEAN:-0}" = 1 ] && rm -rf "$work" && mkdir -p "$work"
	rsync -rc --include='/*.c' --include='/*.h' --include='/*.php' --include='/config.m4' \
		--include='/Makefile.frag' --exclude='/*' /ext/ "$work/"
	[ -d /ext/src ] && rsync -rc --delete --exclude='*.lo' --exclude='*.o' --exclude='*.dep' \
		--exclude='.libs' /ext/src/ "$work/src/"
	cd "$work"
	if [ ! -f Makefile ] || [ config.m4 -nt Makefile ]; then
		{ phpize && ./configure --enable-"$name"; } > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
	fi
	make -j"${FH_JOBS:-8}" > make.log 2>&1 || { grep -vE '^/bin/(ba)?sh ' make.log | tail -80; exit 1; }
	grep -E 'warning:' make.log | sort -u || true
	so=/tmp/$name.so
	cp "modules/$name.so" "$so"
	exec 9>&-
	# Otherwise every test would be skipped and the run would look successful.
	php -n -d display_startup_errors=1 -d extension="$so" -r "exit(extension_loaded('$name') ? 0 : 1);" \
		|| { echo "ERROR: $name.so does not load" >&2; exit 1; }
}

tests() {
	local ini=() paths=()
	while [ "$1" != -- ]; do ini+=("$1"); shift; done; shift
	case ${FH_MODE:-default} in
		opcache) ini+=(-d opcache.enable_cli=1 -d opcache.file_update_protection=0) ;;
		jit) ini+=(-d opcache.enable_cli=1 -d opcache.file_update_protection=0 -d opcache.jit=tracing -d opcache.jit_buffer_size=64M) ;;
	esac
	# run-tests writes next to the tests, so give it a private copy.
	mkdir -p /tmp/run /tmp/san
	cp -r /ext/tests /tmp/run/tests
	cd /tmp/run
	paths=("$@"); [ $# -gt 0 ] || paths=(tests)

	# The wrapper gives every test its own report file.
	cat > /tmp/php <<'W'
#!/bin/bash
t=other
for a in "$@"; do case $a in *.php) t=$(basename "$a" .php) ;; esac; done
for v in ASAN UBSAN LSAN TSAN; do o=${v}_OPTIONS; export "$o=${!o}:log_path=/tmp/san/$t"; done
exec /opt/php/bin/php "$@"
W
	chmod +x /tmp/php
	local extra=() php=/opt/php/bin/php status=0 i
	[ "$FH_VARIANT" = debug ] || php=/tmp/php
	[ "$FH_VARIANT" = asan ] && extra+=(--asan)
	if [ "$FH_VARIANT" = tsan ]; then
		export TEST_TIMEOUT=240 SKIP_PERF_SENSITIVE=1
		# run-tests itself (not the tests, they use -n) warns about a replaced
		# SIGTERM handler under TSan.
		mkdir -p /opt/php/etc; echo "zend.signal_check=0" > /opt/php/etc/php.ini
	fi

	for ((i = 1; i <= ${FH_REPEAT:-1}; i++)); do
		[ "${FH_REPEAT:-1}" -gt 1 ] && echo "=== run $i"
		TEST_PHP_EXECUTABLE=$php NO_INTERACTION=1 /opt/php/bin/php /usr/src/php-src/run-tests.php \
			-q --no-color --no-progress -j"${FH_JOBS:-8}" -g FAIL,BORK,LEAK,XLEAK --show-diff "${extra[@]}" \
			-d extension="$so" "${ini[@]}" "${paths[@]}" > /tmp/log 2>&1 || status=1
		if grep -q '^Number of tests' /tmp/log; then
			sed -n '/^Running selected/,$p' /tmp/log \
				| sed -E '/^(=+|-+)?$/d; /^(Running selected|Spawning|Time taken|Tests warned)/d'
		else
			cat /tmp/log; status=1
		fi
	done
	reports || status=1
	return $status
}

# Groups identical reports and prints one full example of each group.
reports() {
	local files
	files=$(find /tmp/san -type f -size +0 | sort)
	[ -n "$files" ] || { [ "$FH_VARIANT" = debug ] || echo "No sanitizer reports."; return 0; }
	echo "=== sanitizer reports (reports / kind / tests)"
	# shellcheck disable=SC2086
	php -n -r '
		$groups = [];
		foreach (array_slice($argv, 1) as $file) {
			$text = file_get_contents($file);
			$parts = preg_split("/^={18,}\n|(?<=\n)(?=\S+:\d+:\d+: runtime error)/m", $text, -1, PREG_SPLIT_NO_EMPTY);
			foreach ($parts as $part) {
				if (!preg_match("/^SUMMARY: (.*)$|runtime error: (.*)$/m", $part, $m)) continue;
				$key = preg_replace("/0x[0-9a-f]+|\d+ byte\(s\) leaked in \d+ allocation\(s\)/", "*", end($m));
				$groups[$key]["n"] = ($groups[$key]["n"] ?? 0) + 1;
				$groups[$key]["tests"][preg_replace("/\.\d+$/", "", basename($file))] = 1;
				$groups[$key]["text"] ??= $part;
			}
		}
		uasort($groups, fn($a, $b) => $b["n"] <=> $a["n"]);
		foreach ($groups as $key => $g) {
			$tests = array_keys($g["tests"]);
			printf("%5d  %s  [%s%s]\n", $g["n"], $key, implode(", ", array_slice($tests, 0, 4)), count($tests) > 4 ? ", ..." : "");
		}
		foreach (array_slice($groups, 0, 15) as $g) echo "\n==================\n", rtrim($g["text"]), "\n";
		if (!$groups) foreach (array_slice($argv, 1) as $file) echo file_get_contents($file);
	' -- $files
	return 1
}

case $cmd in
	build) build; echo "built $name ($FH_VARIANT)" ;;
	test) build; tests "$@" ;;
	run)
		build
		mkdir -p /tmp/ini; echo "extension=$so" > /tmp/ini/ext.ini
		export PHP_INI_SCAN_DIR=/tmp/ini
		cd /ext
		if type -P -- "$1" >/dev/null && [ ! -f "$1" ]; then exec "$@"; else exec php "$@"; fi ;;
esac
