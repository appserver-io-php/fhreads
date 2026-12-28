<?php
/* parallel has no shared objects. Benchmarks use parallel\Sync (one scalar) and
 * parallel\Channel where that is comparable and skip the rest. */
function spawn(array $tasks, mixed $shared, int $start, int $duration): array {
	$futures = $runtimes = [];
	foreach ($tasks as $task) {
		$r = $runtimes[] = new parallel\Runtime(__DIR__ . '/../tasks.php');
		$futures[] = $r->run(static function ($task, $shared, $start, $duration) {
			return timed($task, $shared, $start, $duration);
		}, [$task, $shared, $start, $duration]);
	}
	return array_map(fn($f) => $f->value(), $futures);
}
