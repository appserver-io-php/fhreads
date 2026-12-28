<?php
/* A report in many pieces: four threads compute them, the main thread collects the
 * arrays (100 rows each). php: the same work without threads, so 4 x that is ideal. */
require __DIR__ . '/lib.php';

if (impl('php', 'php85')) {
	bench_per_s('results_4t', function ($n) {
		for ($i = 0; $i < $n; $i++) if (!rows_ok(make_rows($i), $i)) throw new Exception('wrong result');
	});
	return;
}
if (impl('parallel')) {
	/* Channels instead of futures, see worker.php. */
	$in = new parallel\Channel(parallel\Channel::Infinite); $out = new parallel\Channel(parallel\Channel::Infinite);
	for ($i = 0; $i < 4; $i++) {
		$r = $threads[] = new parallel\Runtime(__DIR__ . '/tasks.php');
		$f[] = $r->run(static function ($in, $out) { pool_rows_channel($in, $out); }, [$in, $out]);
	}
	bench_per_s('results_4t', function ($n) use ($in, $out) {
		for ($i = 0; $i < $n; $i++) $in->send($i);
		for ($sum = $i = 0; $i < $n; $i++) {
			$rows = $out->recv();
			$sum += $rows[0]['id'];
			if (!rows_ok($rows, $rows[0]['id'])) throw new Exception('wrong result');
		}
		if ($sum !== intdiv($n * ($n - 1), 2)) throw new Exception('results lost');
	});
	foreach ($f as $_) $in->send(null);
	foreach ($f as $x) $x->value();
	return;
}
if (impl('swoole')) {
	/* An array arrives as shared containers and is read once with toArray(); that is
	 * faster than serialize(). */
	$in = new Swoole\Thread\Queue; $out = new Swoole\Thread\Queue;
	for ($i = 0; $i < 4; $i++) $threads[] = sw_start('pool_rows', $in, $out);
	bench_per_s('results_4t', function ($n) use ($in, $out) {
		for ($i = 0; $i < $n; $i++) $in->push($i, Swoole\Thread\Queue::NOTIFY_ONE);
		for ($sum = $i = 0; $i < $n; $i++) {
			$rows = $out->pop(-1)->toArray();
			foreach ($rows as &$row) $row = $row->toArray();
			unset($row);
			$sum += $rows[0]['id'];
			if (!rows_ok($rows, $rows[0]['id'])) throw new Exception('wrong result');
		}
		if ($sum !== intdiv($n * ($n - 1), 2)) throw new Exception('results lost');
	});
	for ($i = 0; $i < 4; $i++) $in->push(null, Swoole\Thread\Queue::NOTIFY_ONE);
	array_map('sw_result', $threads);
	return;
}

class RowsTask extends BTask {
	public $rows;
	public function __construct(public $seed) {}
	public function run(): void { $this->rows = b_result(make_rows($this->seed)); }
}
bench_per_s('results_4t', function ($n) {
	$p = b_pool(4);
	$tasks = [];
	for ($i = 0; $i < $n; $i++) { $tasks[$i] = new RowsTask($i); $p->submit($tasks[$i]); }
	$p->shutdown();
	foreach ($tasks as $i => $t) if (!rows_ok(b_unresult($t->rows), $i)) throw new Exception('wrong result');
});
