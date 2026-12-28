<?php
/*
 * Benchmark harness. Each program prints "name<TAB>impl<TAB>value"; the suffix of
 * the name is the unit: _ns per operation, _per_s, or _x (factor).
 *
 * BENCH_IMPL  fhreads | pmmpthread | parallel | swoole
 *             php, php85 (plain objects, one thread, in the two versions of PHP)
 * BENCH_MS    duration of one of the three repetitions, default 100
 */
define('IMPL', getenv('BENCH_IMPL') ?: 'fhreads');
define('REP_NS', 1_000_000 * (int) (getenv('BENCH_MS') ?: 100));
const REPS = 3;

require_once __DIR__ . '/tasks.php';
require_once __DIR__ . '/adapter/' . (IMPL === 'php85' ? 'php' : IMPL) . '.php';

/** True if one of the given implementations is running. */
function impl(string ...$names): bool { return in_array(IMPL, $names, true); }

function median(array $v): float { sort($v); return $v[intdiv(count($v), 2)]; }

function report(string $name, float $value): void {
	printf("%s\t%s\t%s\n", $name, IMPL, $value >= 1000 ? round($value) : round($value, 2));
}

/** Nanoseconds per operation; $f($n) performs $n * $ops operations. */
function measure(callable $f, int $ops = 1): float {
	$time = static function (int $n) use ($f): int {
		$t = hrtime(true); $f($n); return max(1, hrtime(true) - $t);
	};
	for ($n = 1; ($ns = $time($n)) < REP_NS / 10; $n *= 4);
	$n = max(1, (int) ($n * REP_NS / $ns));
	$r = [];
	for ($i = 0; $i < REPS; $i++) $r[] = $time($n) / $n / $ops;
	return median($r);
}

function bench_ns(string|array $names, callable $f, int $ops = 1): void {
	$v = measure($f, $ops);
	foreach ((array) $names as $name) report($name . '_ns', $v);
}
function bench_per_s(string|array $names, callable $f, int $ops = 1): void {
	$v = 1e9 / measure($f, $ops);
	foreach ((array) $names as $name) report($name . '_per_s', $v);
}

/** The rows of a benchmark that exists for fhreads twice: the row $name is the pthreads
 * API, *_fastapi are the classes Fhreads\Queue and Fhreads\Atomic. The others are measured
 * once, with the best they have, and appear in both. */
function both_rows(string $name): array { return impl('fhreads') ? [$name] : [$name, $name . '_fastapi']; }

/**
 * Runs the task (a function of tasks.php) in one thread per entry of $tasks at the
 * same time. Every thread waits for a common start time, so thread creation is not
 * part of the measurement. Returns [ops/s, ops] per thread, median by total rate.
 */
function run_together(array $tasks, mixed $shared): array {
	$runs = [];
	for ($i = 0; $i < REPS; $i++) {
		$start = hrtime(true) + 40_000_000;
		$out = [];
		foreach (spawn($tasks, $shared, $start, REP_NS) as [$ops, $ns, $late]) {
			if ($late) fwrite(STDERR, "warning: a thread of $tasks[0] started " . round($late / 1e6, 1) . " ms late\n");
			$out[] = [$ops * 1e9 / $ns, $ops];
		}
		$runs[] = $out;
	}
	usort($runs, fn($a, $b) => array_sum(array_column($a, 0)) <=> array_sum(array_column($b, 0)));
	return $runs[intdiv(REPS, 2)];
}
function total_rate(array $run): float { return array_sum(array_column($run, 0)); }
