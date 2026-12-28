#!/usr/bin/env bash
# Runs the benchmarks one after the other and prints a Markdown table.
set -euo pipefail
usage() { cat <<'U'
usage: bench/run.sh [-i impl,impl] [-n rounds] [-o file.tsv] [-t file.tsv] [topic...]
  -i  implementations, default fhreads,pmmpthread,parallel,swoole,php (what is not built is
      skipped); php and php85 are plain objects in the PHP 8.6 of fhreads and parallel and
      in the PHP 8.5 of pmmpthread and swoole
  -n  run everything that often, alternating, and use the median, default 1
  -o  where to store the raw lines, default bench/results/latest.tsv
  -t  only print the table of stored results (repeat -t to merge several files)
topics: scalar strings arrays nested queue scaling counter start worker cpu
        config cache jobs results latency
bench/rivals.sh builds parallel and Swoole.
environment:
  FHREADS_SO  extension to test, default build/ext-release/modules/fhreads.so
  BENCH_INI   ini settings for all PHPs, default "-d opcache.enable_cli=1" (no JIT)
  BENCH_MS    duration of one of three repetitions in ms, default 100
U
}
bench=$(cd "$(dirname "$0")" && pwd); build=$bench/../build
impls=fhreads,pmmpthread,parallel,swoole,php rounds=1 out=$bench/results/latest.tsv tables=()
while getopts i:n:o:t:h o; do case $o in
	i) impls=$OPTARG ;; n) rounds=$OPTARG ;; o) out=$OPTARG ;; t) tables+=("$OPTARG") ;; h) usage; exit ;; *) usage >&2; exit 2 ;;
esac; done
shift $((OPTIND - 1))
table() { "$build/php-release/bin/php" -n "$bench/table.php" "$@"; }
[ ${#tables[@]} -eq 0 ] || { table "${tables[@]}"; exit; }

topics=("$@"); [ $# -gt 0 ] || topics=(scalar strings arrays nested queue scaling counter start worker cpu config cache jobs results latency)
# A private copy: somebody may rebuild the extension during the run.
FHREADS_SO=${FHREADS_SO:-$build/ext-release/modules/fhreads.so}
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
if [ -f "$FHREADS_SO" ]; then cp "$FHREADS_SO" "$tmp/fhreads.so"; fi
FHREADS_SO=$tmp/fhreads.so

php_for() { # sets $php for an implementation, fails if it is not built
	local so=
	php=("$build/php-release/bin/php" -n)
	case $1 in
		fhreads) so=$FHREADS_SO ;;
		pmmpthread) php=("$build/php85-release/bin/php" -n); so=$build/pmmpthread/modules/pmmpthread.so ;;
		parallel) so=$build/parallel-1.2.16/modules/parallel.so ;;
		# By default Swoole compiles its PHP library again in every thread (7 ms); nothing here needs it.
		swoole) php=("$build/php85-release/bin/php" -n -d swoole.enable_library=0); so=$build/swoole-6.3.3/modules/swoole.so ;;
		php) ;;
		php85) php=("$build/php85-release/bin/php" -n) ;;
		*) echo "unknown implementation $1" >&2; exit 2 ;;
	esac
	[ -z "$so" ] && return
	[ -f "$so" ] || return 1
	php+=(-d extension="$(cd "$(dirname "$so")" && pwd)/$(basename "$so")")
}

# Other work on the machine falsifies the results: wait for it, but at most a
# minute per run.
waited=0
wait_idle() {
	local busy
	while busy=$(ps -A -o %cpu= | tr , . | LC_ALL=C awk '{s += $1} END {print int(s)}') && [ "$busy" -gt 250 ]; do
		if [ $waited -ge 60 ]; then
			echo "warning: other processes use $busy % CPU, the following results are unreliable" >&2
			return
		fi
		sleep 2; waited=$((waited + 2))
	done
}

mkdir -p "$(dirname "$out")"; : > "$out"
failed=0
one() { # one <impl> <topic> <php args...>
	local impl=$1 topic=$2; shift 2
	# macOS has no timeout(1).
	BENCH_IMPL=$impl perl -e 'alarm shift; exec @ARGV' 90 "${php[@]}" "$@" "$bench/$topic.php" \
		| tee >(grep -E '^[a-z0-9_]+	[a-z0-9]+	[0-9.]+$' >> "$out") >&2 \
		|| { echo "FAILED: $topic with $impl (status ${PIPESTATUS[0]})" >&2; failed=1; }
}
read -ra ini <<< "${BENCH_INI:--d opcache.enable_cli=1}"
for ((round = 0; round < rounds; round++)); do for topic in "${topics[@]}"; do
	for impl in ${impls//,/ }; do
		wait_idle
		php_for "$impl" || { echo "skipping $impl: not built" >&2; impls=$(sed "s/$impl//;s/,,/,/;s/^,//;s/,$//" <<< "$impls"); continue; }
		case $topic:$impl in
			scalar:php*|strings:php*|arrays:php*|nested:php*|cpu:php|cpu:php85|results:php*) one "$impl" "$topic" "${ini[@]}" ;;
			*:php*|nested:parallel|arrays:parallel|cache:parallel) continue ;;
			start:*) one "$impl" start -d opcache.enable_cli=0; one "$impl" start -d opcache.enable_cli=1 ;;
			*) one "$impl" "$topic" "${ini[@]}" ;;
		esac
	done
done; done
table "$out"
exit $failed
