<?php
/* All threads change the same integer. sync_counter: read and write in a critical
 * section, as for any other data. atomic_counter: the best way of each library for
 * this very purpose; for parallel and pmmpthread that is the critical section again.
 * For fhreads it is a Mutex, and Fhreads\Atomic in the rows *_fastapi. */
require __DIR__ . '/lib.php';

function count_in_threads(string|array $names, string $task, mixed $shared, Closure $value): void {
	foreach ([1, 4, 8] as $n) {
		$run = [];
		$before = $value();
		$ops = 0;
		for ($i = 0; $i < REPS; $i++) {
			$rate = 0;
			foreach (spawn(array_fill(0, $n, $task), $shared, hrtime(true) + 40_000_000, REP_NS) as [$k, $ns]) {
				$rate += $k * 1e9 / $ns;
				$ops += $k;
			}
			$run[] = $rate;
		}
		$count = $value() - $before;
		if ($count !== $ops) throw new Exception("lost updates: $count instead of $ops");
		foreach ((array) $names as $name) report("{$name}_{$n}t_per_s", median($run));
	}
}

if (impl('parallel')) {
	$s = new parallel\Sync(0);
	foreach (['sync_counter', both_rows('atomic_counter')] as $names) count_in_threads($names, 'task_count_sync', $s, $s->get(...));
} elseif (impl('swoole')) {
	$a = new Swoole\Thread\Atomic\Long(0);
	$m = new Swoole\Thread\Map;
	$m['lock'] = new Swoole\Thread\Lock;
	$m['int'] = $a;
	count_in_threads('sync_counter', 'task_count_lock', $m, $a->get(...));
	count_in_threads(both_rows('atomic_counter'), 'task_count_atomic', $a, $a->get(...));
} else {
	$o = new BShared;
	$o->int = 0;
	count_in_threads('sync_counter', 'task_count', $o, fn() => $o->int);
	if (impl('fhreads')) $o->other = Mutex::create();
	count_in_threads(both_rows('atomic_counter'), impl('fhreads') ? 'task_count_mutex' : 'task_count', $o, fn() => $o->int);
	if (impl('fhreads')) {
		$a = new Fhreads\Atomic;
		count_in_threads('atomic_counter_fastapi', 'task_count_atomic', $a, $a->get(...));
	}
}
