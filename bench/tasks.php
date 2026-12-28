<?php
/* Work for run_together(). Runs in every implementation and in every thread. */

/** Calls $task($shared) until the time is over; the task returns its operation count. */
function timed(string $task, mixed $shared, int $start, int $duration): array {
	$late = max(0, hrtime(true) - $start);
	while (($t0 = hrtime(true)) < $start) if ($start - $t0 > 2_000_000) usleep(500);
	$end = $t0 + $duration;
	$ops = 0;
	do { $ops += $task($shared); } while (($t = hrtime(true)) < $end);
	return [$ops, $t - $t0, $late];
}

function task_read_int($o): int {
	for ($i = 0; $i < 20; $i++) { $x = $o->int; $x = $o->int; $x = $o->int; $x = $o->int; $x = $o->int; }
	return 100;
}
function task_read_str4k($o): int {
	for ($i = 0; $i < 20; $i++) { $x = $o->str4k; $x = $o->str4k; $x = $o->str4k; $x = $o->str4k; $x = $o->str4k; }
	return 100;
}
function task_read_array($o): int {
	for ($i = 0; $i < 20; $i++) { $x = $o->arr[1]; $x = $o->arr[30]; $x = $o->arr[50]; $x = $o->arr[70]; $x = $o->arr[99]; }
	return 100;
}
/* A writer that changes another property of the same object every ~10 us. */
function task_write_other($o): int {
	$o->other = hrtime(true); usleep(10);
	return 1;
}
function task_read_sync($s): int {
	for ($i = 0; $i < 20; $i++) { $x = $s->get(); $x = $s->get(); $x = $s->get(); $x = $s->get(); $x = $s->get(); }
	return 100;
}

/* The same for Swoole: a string or a list in a Map, an integer in an Atomic. */
function task_read_str4k_map($m): int {
	for ($i = 0; $i < 20; $i++) { $x = $m['str4k']; $x = $m['str4k']; $x = $m['str4k']; $x = $m['str4k']; $x = $m['str4k']; }
	return 100;
}
function task_read_array_map($m): int {
	for ($i = 0; $i < 20; $i++) { $x = $m['arr'][1]; $x = $m['arr'][30]; $x = $m['arr'][50]; $x = $m['arr'][70]; $x = $m['arr'][99]; }
	return 100;
}
function task_write_other_map($m): int {
	$m['other'] = hrtime(true); usleep(10);
	return 1;
}

/* Critical sections. 100 per call, so that looking at the clock costs nothing. */
function task_count($o): int {
	for ($i = 0; $i < 100; $i++) $o->synchronized(function ($o) { $o->int++; }, $o);
	return 100;
}
function task_count_mutex($o): int {
	$mutex = $o->other;
	for ($i = 0; $i < 100; $i++) { Mutex::lock($mutex); $o->int++; Mutex::unlock($mutex); }
	return 100;
}
function task_count_sync($s): int {
	for ($i = 0; $i < 100; $i++) $s(function () use ($s) { $s->set($s->get() + 1); });
	return 100;
}
function task_count_lock($m): int {
	$lock = $m['lock']; $n = $m['int'];
	for ($i = 0; $i < 100; $i++) { $lock->lock(); $n->set($n->get() + 1); $lock->unlock(); }
	return 100;
}
function task_count_atomic($n): int {
	for ($i = 0; $i < 100; $i++) $n->add();
	return 100;
}

/* Pure computation without allocations. */
function task_mandelbrot($_): int {
	for ($px = 0; $px < 40; $px++) {
		$cr = $px / 40 * 3 - 2; $ci = 0.3; $zr = $zi = 0.0;
		for ($i = 0; $i < 200 && $zr * $zr + $zi * $zi < 4; $i++) {
			$t = $zr * $zr - $zi * $zi + $cr; $zi = 2 * $zr * $zi + $ci; $zr = $t;
		}
	}
	return 1;
}
/* Strings, arrays, objects and internal functions: mostly the allocator. */
function task_alloc($_): int {
	$a = [];
	for ($i = 0; $i < 100; $i++) {
		$o = new stdClass; $o->id = $i; $o->name = "item $i";
		$a[md5($o->name)] = $o;
	}
	ksort($a);
	strlen(json_encode($a));
	return 1;
}

/* config.php: what a request reads from the configuration. */
function read_config($c): int {
	$db = $c['db']; $cache = $c['cache']; $mail = $c['mail'];
	return strlen($db['host']) + $db['port'] + strlen($db['user']) + strlen($db['password'])
		+ strlen($cache['host']) + $cache['port'] + $cache['ttl']
		+ strlen($mail['transport']) + strlen($mail['from']) + $mail['limits']['per_minute'];
}
function task_config($o): int {
	for ($i = 0; $i < 100; $i++) $sum = read_config($o->config);
	return $sum === CONFIG_SUM ? 100 : throw new Exception('wrong configuration');
}
function task_config_map($m): int {
	for ($i = 0; $i < 100; $i++) $sum = read_config($m['config']);
	return $sum === CONFIG_SUM ? 100 : throw new Exception('wrong configuration');
}
/* By hand: every thread keeps a copy and compares a shared version number. */
function task_config_copy($shared): int {
	static $config, $seen;
	$version = $shared['version'];
	for ($i = 0; $i < 100; $i++) {
		if (($v = $version->get()) !== $seen) { $config = unserialize($shared['source']); $seen = $v; }
		$sum = read_config($config);
	}
	return $sum === CONFIG_SUM ? 100 : throw new Exception('wrong configuration');
}
function task_config_copy_object($o): int {
	static $config, $seen;
	for ($i = 0; $i < 100; $i++) {
		if (($v = $o->int) !== $seen) { $config = unserialize($o->config); $seen = $v; }
		$sum = read_config($config);
	}
	return $sum === CONFIG_SUM ? 100 : throw new Exception('wrong configuration');
}
function make_config(): array {
	$tag = bin2hex(random_bytes(4)); /* not a literal: those need no copy */
	$c = [];
	foreach (['db', 'cache', 'mail', 'log', 'queue', 'search', 'session', 'storage', 'auth', 'views'] as $section) {
		$c[$section] = ['host' => "$section.$tag", 'port' => 1000, 'user' => "user-$tag", 'password' => "secret-$tag", 'ttl' => 60,
			'transport' => "smtp-$tag", 'from' => "$section@$tag", 'limits' => ['per_minute' => 100, 'per_hour' => 1000]];
		for ($i = 0; $i < 10; $i++) $c[$section]["option$i"] = "$tag$i";
	}
	return $c;
}
define('CONFIG_SUM', read_config(make_config()));

/* cache.php: 9 of 10 operations read an entry, one replaces it. Works on everything with []. */
function task_cache($cache): int {
	static $keys = [], $values = [], $pos;
	if (!$keys) {
		for ($i = 0; $i < 1000; $i++) $keys[] = "user:$i:profile";
		for ($i = 0; $i < 16; $i++) $values[] = str_repeat(chr(65 + $i), 100);
		$pos = hrtime(true) % 1000;
	}
	$length = 0;
	for ($i = 0; $i < 10; $i++) {
		for ($j = 0; $j < 9; $j++) { $pos = ($pos + 379) % 1000; $length += strlen($cache[$keys[$pos]]); }
		$pos = ($pos + 379) % 1000;
		$cache[$keys[$pos]] = $values[$pos & 15];
	}
	return $length === 9000 ? 100 : throw new Exception('wrong cache content');
}

/* Threads for Swoole that serve one measurement after the other, until the count is null. */
function consume_numbers_queue($q, $counts, $sums): void {
	while (($n = $counts->pop(-1)) !== null) {
		for ($sum = $i = 0; $i < $n; $i++) $sum += $q->pop(-1);
		$sums->push($sum, Swoole\Thread\Queue::NOTIFY_ONE);
	}
}

/* jobs.php: strings of 1 KB; an empty one ends a consumer. */
function job(int $i): string { return str_pad((string) $i, 1024, ' '); }
function produce_channel($c, int $n): void { for ($i = 1; $i <= $n; $i++) $c->send(job($i)); }
function consume_channel($c): int { for ($sum = 0; ($job = $c->recv()) !== ''; ) $sum += (int) $job; return $sum; }
function produce_queue($q, $counts, $done): void {
	while (($n = $counts->pop(-1)) !== null) {
		for ($i = 1; $i <= $n; $i++) $q->push(job($i), Swoole\Thread\Queue::NOTIFY_ONE);
		$done->push(true, Swoole\Thread\Queue::NOTIFY_ONE);
	}
}
function consume_queue($q, $sums): void {
	$sum = 0;
	while (($job = $q->pop(-1)) !== null) {
		if ($job !== '') { $sum += (int) $job; continue; }
		$sums->push($sum, Swoole\Thread\Queue::NOTIFY_ONE);
		$sum = 0;
		usleep(1000); /* leave the other end marks to the others */
	}
}

/* latency.php: answers every number with the next one. */
function answer_channel($in, $out): void { while (($x = $in->recv()) >= 0) $out->send($x + 1); }
function answer_queue($in, $out): void {
	while (($x = $in->pop(-1)) >= 0) $out->push($x + 1, Swoole\Thread\Queue::NOTIFY_ONE);
}

/* results.php: one piece of a report, an array of 100 rows. */
function make_rows(int $seed): array {
	$rows = [];
	for ($i = 0; $i < 100; $i++) {
		$score = 0.0;
		for ($j = 1; $j < 20; $j++) $score += sqrt($seed + $i * $j);
		$rows[] = ['id' => $seed + $i, 'name' => "row $i of $seed", 'score' => $score];
	}
	return $rows;
}
function rows_ok(array $rows, int $seed): bool { return count($rows) === 100 && $rows[99]['id'] === $seed + 99; }

/* worker.php and results.php: pools for parallel and Swoole, tasks and results in queues. */
function pool_number_channel($in, $out): void { while (($x = $in->recv()) !== null) $out->send($x); }
function pool_rows_channel($in, $out): void { while (($x = $in->recv()) !== null) $out->send(make_rows($x)); }
function pool_number($in, $out): void { while (($x = $in->pop(-1)) !== null) $out->push($x, Swoole\Thread\Queue::NOTIFY_ONE); }
function pool_rows($in, $out): void {
	while (($x = $in->pop(-1)) !== null) $out->push(make_rows($x), Swoole\Thread\Queue::NOTIFY_ONE);
}
