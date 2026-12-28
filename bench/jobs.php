<?php
/* A queue of jobs, strings of 1 KB, between 4 producers and 4 consumers that sleep when
 * there is nothing to do. The queue is bounded where the library allows it. */
require __DIR__ . '/lib.php';

const JOB_THREADS = 4;
const JOB_LIMIT = 1000;

function check_jobs(iterable $sums, int $per_thread): void {
	$sum = 0;
	foreach ($sums as $s) $sum += $s;
	if ($sum !== JOB_THREADS * intdiv($per_thread * ($per_thread + 1), 2)) throw new Exception('jobs lost');
}

if (impl('parallel')) {
	$threads = [];
	for ($i = 0; $i < 2 * JOB_THREADS; $i++) $threads[] = new parallel\Runtime(__DIR__ . '/tasks.php');
	bench_per_s(both_rows('jobs_4p4c'), function ($n) use ($threads) {
		$c = new parallel\Channel(JOB_LIMIT);
		$consumers = $producers = [];
		for ($i = 0; $i < JOB_THREADS; $i++) {
			$consumers[] = $threads[$i]->run(static function ($c) { return consume_channel($c); }, [$c]);
			$producers[] = $threads[JOB_THREADS + $i]->run(static function ($c, $n) { produce_channel($c, $n); }, [$c, $n]);
		}
		foreach ($producers as $p) $p->value();
		foreach ($consumers as $_) $c->send('');
		check_jobs(array_map(fn($f) => $f->value(), $consumers), $n);
	}, JOB_THREADS);
	return;
}
if (impl('swoole')) {
	[$q, $counts, $done, $sums] = array_map(fn() => new Swoole\Thread\Queue, range(1, 4));
	for ($i = 0; $i < JOB_THREADS; $i++) {
		$threads[] = sw_start('consume_queue', $q, $sums);
		$threads[] = sw_start('produce_queue', $q, $counts, $done);
	}
	$repeat = function (callable $f) { for ($r = [], $i = 0; $i < JOB_THREADS; $i++) $r[] = $f(); return $r; };
	bench_per_s(both_rows('jobs_4p4c'), function ($n) use ($q, $counts, $done, $sums, $repeat) {
		$repeat(fn() => $counts->push($n, Swoole\Thread\Queue::NOTIFY_ONE));
		$repeat(fn() => $done->pop(-1));
		$repeat(fn() => $q->push('', Swoole\Thread\Queue::NOTIFY_ONE));
		check_jobs($repeat(fn() => $sums->pop(-1)), $n);
	}, JOB_THREADS);
	$repeat(fn() => $counts->push(null, Swoole\Thread\Queue::NOTIFY_ONE));
	$repeat(fn() => $q->push(null, Swoole\Thread\Queue::NOTIFY_ONE));
	array_map('sw_result', $threads);
	return;
}

class JobProducer extends BThread {
	public function __construct(public $queue, public $count) {}
	public function run(): void {
		$q = $this->queue;
		$n = $this->count;
		for ($i = 1; $i <= $n; $i++) put_job($q, job($i));
	}
}
function put_job($q, string $job): void {
	$q->synchronized(function () use ($q, $job) {
		while (count($q) >= JOB_LIMIT) $q->wait();
		$q[] = $job;
		$q->notifyOne();
	});
}
class JobConsumer extends BThread {
	public $sum;
	public function __construct(public $queue) {}
	public function run(): void {
		$q = $this->queue;
		$sum = 0;
		do {
			$job = $q->synchronized(function () use ($q) {
				while (!count($q)) $q->wait();
				$job = $q->shift();
				if (count($q) === JOB_LIMIT - 1) $q->notify(); /* all: every producer may continue */
				return $job;
			});
			$sum += (int) $job;
		} while ($job !== '');
		$this->sum = $sum;
	}
}
bench_per_s(both_rows('jobs_4p4c'), function ($n) {
	$q = b_queue();
	$consumers = $producers = [];
	for ($i = 0; $i < JOB_THREADS; $i++) {
		$consumers[] = $t = new JobConsumer($q); b_start($t);
		$producers[] = $t = new JobProducer($q, $n); b_start($t);
	}
	foreach ($producers as $t) $t->join();
	foreach ($consumers as $_) put_job($q, '');
	foreach ($consumers as $t) $t->join();
	check_jobs(array_map(fn($t) => $t->sum, $consumers), $n);
}, JOB_THREADS);

if (impl('fhreads')) {
	class QueueProducer extends BThread {
		public function __construct(public $queue, public $count) {}
		public function run(): void {
			$q = $this->queue;
			$n = $this->count;
			for ($i = 1; $i <= $n; $i++) $q->put(job($i));
		}
	}
	class QueueConsumer extends BThread {
		public $sum;
		public function __construct(public $queue) {}
		public function run(): void {
			$q = $this->queue;
			for ($sum = 0; ($job = $q->take()) !== null; ) $sum += (int) $job;
			$this->sum = $sum;
		}
	}
	bench_per_s('jobs_4p4c_fastapi', function ($n) {
		$q = new Fhreads\Queue(JOB_LIMIT);
		$consumers = $producers = [];
		for ($i = 0; $i < JOB_THREADS; $i++) {
			$consumers[] = $t = new QueueConsumer($q); b_start($t);
			$producers[] = $t = new QueueProducer($q, $n); b_start($t);
		}
		foreach ($producers as $t) $t->join();
		$q->close();
		foreach ($consumers as $t) $t->join();
		check_jobs(array_map(fn($t) => $t->sum, $consumers), $n);
	}, JOB_THREADS);
}
