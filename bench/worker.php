<?php
/* Throughput of tiny tasks: one Worker, then a pool of four. Includes creating
 * the task objects and reading every result. Only fhreads and pmmpthread also start and
 * stop their threads in the measurement, because results are complete after shutdown(). */
require __DIR__ . '/lib.php';

if (impl('parallel')) {
	/* Not one run() per task: in 1.2.16 that reads the source file of the closure
	 * every time (30 us here). Threads that loop over a channel are far faster. */
	foreach (['worker_tasks' => 1, 'pool4_tasks' => 4] as $name => $workers) {
		$in = new parallel\Channel(parallel\Channel::Infinite); $out = new parallel\Channel(parallel\Channel::Infinite);
		$threads = $f = [];
		for ($i = 0; $i < $workers; $i++) {
			$r = $threads[] = new parallel\Runtime(__DIR__ . '/tasks.php');
			$f[] = $r->run(static function ($in, $out) { pool_number_channel($in, $out); }, [$in, $out]);
		}
		bench_per_s($name, function ($n) use ($in, $out) {
			for ($i = 0; $i < $n; $i++) $in->send($i);
			for ($sum = $i = 0; $i < $n; $i++) $sum += $out->recv();
			if ($sum !== intdiv($n * ($n - 1), 2)) throw new Exception('tasks lost');
		});
		foreach ($f as $_) $in->send(null);
		foreach ($f as $x) $x->value();
	}
	return;
}

if (impl('swoole')) {
	/* It has no task class; its examples make a pool of a queue and threads that loop. */
	foreach (['worker_tasks' => 1, 'pool4_tasks' => 4] as $name => $workers) {
		$in = new Swoole\Thread\Queue; $out = new Swoole\Thread\Queue;
		$threads = [];
		for ($i = 0; $i < $workers; $i++) $threads[] = sw_start('pool_number', $in, $out);
		bench_per_s($name, function ($n) use ($in, $out) {
			for ($i = 0; $i < $n; $i++) $in->push($i, Swoole\Thread\Queue::NOTIFY_ONE);
			for ($sum = $i = 0; $i < $n; $i++) $sum += $out->pop(-1);
			if ($sum !== intdiv($n * ($n - 1), 2)) throw new Exception('tasks lost');
		});
		foreach ($threads as $t) $in->push(null, Swoole\Thread\Queue::NOTIFY_ONE);
		array_map('sw_result', $threads);
	}
	return;
}

class NumberTask extends BTask {
	public $result;
	public function __construct(public $number) {}
	public function run(): void { $this->result = $this->number; }
}
function check(array $tasks): void {
	foreach ($tasks as $i => $t) if ($t->result !== $i) throw new Exception('task did not run');
}
bench_per_s('worker_tasks', function ($n) {
	$w = new BWorker;
	b_start($w);
	$tasks = [];
	for ($i = 0; $i < $n; $i++) { $tasks[$i] = new NumberTask($i); $w->stack($tasks[$i]); }
	$w->shutdown();
	check($tasks);
});
bench_per_s('pool4_tasks', function ($n) {
	$p = b_pool(4);
	$tasks = [];
	for ($i = 0; $i < $n; $i++) { $tasks[$i] = new NumberTask($i); $p->submit($tasks[$i]); }
	$p->shutdown();
	check($tasks);
});
