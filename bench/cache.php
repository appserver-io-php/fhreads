<?php
/* A cache with 1000 string keys and strings of 100 bytes. All threads read (90 %) and
 * replace (10 %) entries at random. parallel has nothing to build that with. */
require __DIR__ . '/lib.php';
if (impl('parallel')) return;

$cache = impl('swoole') ? new Swoole\Thread\Map : b_queue();
for ($i = 0; $i < 1000; $i++) $cache["user:$i:profile"] = str_repeat('-', 100);
foreach ([1, 4, 8] as $n) report("cache_{$n}t_per_s", total_rate(run_together(array_fill(0, $n, 'task_cache'), $cache)));
