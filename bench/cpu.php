<?php
/* Independent computation in N threads compared with the same work in the main
 * thread: ideally N times as fast. mandelbrot does not allocate, alloc does. */
require __DIR__ . '/lib.php';

foreach (['mandelbrot', 'alloc'] as $what) {
	$task = "task_$what";
	$seq = 1e9 / measure(function ($n) use ($task) { for ($i = 0; $i < $n; $i++) $task(null); });
	report("cpu_{$what}_seq_per_s", $seq);
	if (impl('php', 'php85')) continue;
	foreach ([1, 2, 4, 8] as $n) {
		report("cpu_{$what}_{$n}t_x", total_rate(run_together(array_fill(0, $n, $task), null)) / $seq);
	}
}
