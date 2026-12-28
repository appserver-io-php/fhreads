<?php
/* A nested configuration with string keys that another thread may replace at any time.
 * One operation = one request that reads ten values from it.
 * config_read: from the shared structure of the library.
 * config_copy: by hand, a copy in every thread and a shared version number. fhreads does
 * that itself, so its line is the same measurement again. parallel can do only this. */
require __DIR__ . '/lib.php';

$config = make_config();
$runs = [];
if (impl('parallel')) {
	$runs['config_copy'] = ['task_config_copy', ['version' => new parallel\Sync(1), 'source' => serialize($config)]];
} elseif (impl('swoole')) {
	$runs['config_read'] = ['task_config_map', new Swoole\Thread\Map(['config' => $config])];
	$m = new Swoole\Thread\Map(['source' => serialize($config)]);
	$m['version'] = new Swoole\Thread\Atomic\Long(1);
	$runs['config_copy'] = ['task_config_copy', $m];
} else {
	$o = new BShared;
	$o->config = b_array($config);
	$runs['config_read'] = ['task_config', $o];
	$runs['config_copy'] = $runs['config_read'];
	if (impl('pmmpthread')) {
		$copy = new BShared;
		$copy->config = serialize($config);
		$runs['config_copy'] = ['task_config_copy_object', $copy];
	}
}
foreach ($runs as $name => [$task, $shared]) {
	foreach ([1, 8] as $n) report("{$name}_{$n}t_per_s", total_rate(run_together(array_fill(0, $n, $task), $shared)));
}
