<?php
/* The same reads of one shared object from 1 to 8 threads at once. Total reads per
 * second: perfect scaling is N times the first line. */
require __DIR__ . '/lib.php';
$long = bin2hex(random_bytes(2048));

if (impl('parallel')) {
	foreach ([1, 2, 4, 8] as $n) {
		report("read_int_{$n}t_per_s", total_rate(run_together(array_fill(0, $n, 'task_read_sync'), new parallel\Sync(1))));
	}
	foreach ([1, 2, 4, 8] as $n) {
		report("read_str4k_{$n}t_per_s", total_rate(run_together(array_fill(0, $n, 'task_read_sync'), new parallel\Sync($long))));
	}
	return;
}
if (impl('swoole')) {
	$m = new Swoole\Thread\Map(['str4k' => $long, 'arr' => range(1, 100), 'other' => 0]);
	foreach (['int' => 'sync', 'str4k' => 'str4k_map', 'array' => 'array_map'] as $what => $task) {
		foreach ([1, 2, 4, 8] as $n) {
			$shared = $what === 'int' ? new Swoole\Thread\Atomic\Long(1) : $m;
			report("read_{$what}_{$n}t_per_s", total_rate(run_together(array_fill(0, $n, "task_read_$task"), $shared)));
		}
	}
	$run = run_together([...array_fill(0, 7, 'task_read_str4k_map'), 'task_write_other_map'], $m);
	report('read_str4k_7t_1writer_per_s', total_rate(array_slice($run, 0, 7)));
	return;
}

$o = new BShared;
$o->str4k = $long;
$o->arr = b_array(range(1, 100));
foreach (['int', 'str4k', 'array'] as $what) {
	foreach ([1, 2, 4, 8] as $n) {
		report("read_{$what}_{$n}t_per_s", total_rate(run_together(array_fill(0, $n, "task_read_$what"), $o)));
	}
}
/* 7 readers while an eighth thread changes another property of the object. */
$run = run_together([...array_fill(0, 7, 'task_read_str4k'), 'task_write_other'], $o);
report('read_str4k_7t_1writer_per_s', total_rate(array_slice($run, 0, 7)));
