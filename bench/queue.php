<?php
/* A queue of integers: append/shift in one thread, then one producer and one
 * consumer thread that sleep with wait() while there is nothing to do. */
require __DIR__ . '/lib.php';

const QUEUE_LIMIT = 1000;

if (impl('parallel')) {
	$c = new parallel\Channel(parallel\Channel::Infinite);
	bench_ns('queue_append_shift', function ($n) use ($c) {
		for ($i = 0; $i < $n; $i++) $c->send($i);
		for ($i = 0; $i < $n; $i++) $x = $c->recv();
	});
	$consumer = new parallel\Runtime;
	bench_ns(both_rows('queue_producer_consumer'), function ($n) use ($consumer) {
		$c = new parallel\Channel(QUEUE_LIMIT);
		$f = $consumer->run(static function ($c, $n) { for ($sum = $i = 0; $i < $n; $i++) $sum += $c->recv(); return $sum; }, [$c, $n]);
		for ($i = 0; $i < $n; $i++) $c->send($i);
		if ($f->value() !== intdiv($n * ($n - 1), 2)) throw new Exception('items lost');
	});
	return;
}

if (impl('swoole')) {
	$q = new Swoole\Thread\Queue;
	bench_ns('queue_append_shift', function ($n) use ($q) {
		for ($i = 0; $i < $n; $i++) $q->push($i);
		for ($i = 0; $i < $n; $i++) $x = $q->pop();
		if ($x !== $n - 1) throw new Exception('wrong order');
	});
	/* Unbounded, as in its documentation: the queue cannot wait for free space. */
	$counts = new Swoole\Thread\Queue; $sums = new Swoole\Thread\Queue;
	$t = sw_start('consume_numbers_queue', $q, $counts, $sums);
	bench_ns(both_rows('queue_producer_consumer'), function ($n) use ($q, $counts, $sums) {
		$counts->push($n, Swoole\Thread\Queue::NOTIFY_ONE);
		for ($i = 0; $i < $n; $i++) $q->push($i, Swoole\Thread\Queue::NOTIFY_ONE);
		if ($sums->pop(-1) !== intdiv($n * ($n - 1), 2)) throw new Exception('items lost');
	});
	$counts->push(null, Swoole\Thread\Queue::NOTIFY_ONE);
	sw_result($t);
	return;
}

$q = b_queue();
bench_ns('queue_append_shift', function ($n) use ($q) {
	for ($i = 0; $i < $n; $i++) $q[] = $i;
	for ($i = 0; $i < $n; $i++) $x = $q->shift();
	if ($x !== $n - 1) throw new Exception('wrong order');
});

class Consumer extends BThread {
	public $sum = 0;
	public function __construct(public $queue, public $count) {}
	public function run(): void {
		$q = $this->queue;
		$n = $this->count;
		$sum = 0;
		for ($i = 0; $i < $n; $i++) {
			$sum += $q->synchronized(function ($q) {
				while (!count($q)) $q->wait();
				$x = $q->shift();
				if (count($q) === QUEUE_LIMIT - 1) $q->notify();
				return $x;
			}, $q);
		}
		$this->sum = $sum;
	}
}
bench_ns(both_rows('queue_producer_consumer'), function ($n) {
	$q = b_queue();
	$t = new Consumer($q, $n);
	b_start($t);
	for ($i = 0; $i < $n; $i++) {
		$q->synchronized(function ($q, $i) {
			while (count($q) >= QUEUE_LIMIT) $q->wait();
			$q[] = $i;
			if (count($q) === 1) $q->notify();
		}, $q, $i);
	}
	$t->join();
	if ($t->sum !== intdiv($n * ($n - 1), 2)) throw new Exception('items lost');
});

if (impl('fhreads')) {
	class QueueConsumer extends BThread {
		public $sum;
		public function __construct(public $queue, public $count) {}
		public function run(): void {
			$q = $this->queue;
			$n = $this->count;
			for ($sum = $i = 0; $i < $n; $i++) $sum += $q->take();
			$this->sum = $sum;
		}
	}
	bench_ns('queue_producer_consumer_fastapi', function ($n) {
		$q = new Fhreads\Queue(QUEUE_LIMIT);
		$t = new QueueConsumer($q, $n);
		b_start($t);
		for ($i = 0; $i < $n; $i++) $q->put($i);
		$t->join();
		if ($t->sum !== intdiv($n * ($n - 1), 2)) throw new Exception('items lost');
	});
}
