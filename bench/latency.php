<?php
/* A request to a sleeping thread and its answer, one at a time. */
require __DIR__ . '/lib.php';

if (impl('parallel')) {
	$thread = new parallel\Runtime(__DIR__ . '/tasks.php');
	$in = new parallel\Channel(1); $out = new parallel\Channel(1);
	$f = $thread->run(static function ($in, $out) { answer_channel($in, $out); }, [$in, $out]);
	bench_ns(both_rows('round_trip'), function ($n) use ($in, $out) {
		for ($i = 0; $i < $n; $i++) { $in->send($i); if ($out->recv() !== $i + 1) throw new Exception('wrong answer'); }
	});
	$in->send(-1);
	$f->value();
	return;
}
if (impl('swoole')) {
	$in = new Swoole\Thread\Queue; $out = new Swoole\Thread\Queue;
	$t = sw_start('answer_queue', $in, $out);
	bench_ns(both_rows('round_trip'), function ($n) use ($in, $out) {
		for ($i = 0; $i < $n; $i++) {
			$in->push($i, Swoole\Thread\Queue::NOTIFY_ONE);
			if ($out->pop(-1) !== $i + 1) throw new Exception('wrong answer');
		}
	});
	$in->push(-1, Swoole\Thread\Queue::NOTIFY_ONE);
	sw_result($t);
	return;
}

class Server extends BThread {
	public function __construct(public $box) {}
	public function run(): void {
		$box = $this->box;
		$box->synchronized(function () use ($box) {
			for (;;) {
				while (($x = $box->int) === null) $box->wait();
				if ($x < 0) return;
				$box->int = null;
				$box->other = $x + 1;
				$box->notify();
			}
		});
	}
}
$box = new BShared;
$box->int = $box->other = null;
$server = new Server($box);
b_start($server);
bench_ns(both_rows('round_trip'), function ($n) use ($box) {
	for ($i = 0; $i < $n; $i++) {
		$answer = $box->synchronized(function () use ($box, $i) {
			$box->int = $i;
			$box->notify();
			while (($x = $box->other) === null) $box->wait();
			$box->other = null;
			return $x;
		});
		if ($answer !== $i + 1) throw new Exception('wrong answer');
	}
});
$box->synchronized(function () use ($box) { $box->int = -1; $box->notify(); });
$server->join();

if (impl('fhreads')) {
	class QueueServer extends BThread {
		public function __construct(public $in, public $out) {}
		public function run(): void {
			$in = $this->in; $out = $this->out;
			while (($x = $in->take()) !== null) $out->put($x + 1);
		}
	}
	$in = new Fhreads\Queue(1); $out = new Fhreads\Queue(1);
	$server = new QueueServer($in, $out);
	b_start($server);
	bench_ns('round_trip_fastapi', function ($n) use ($in, $out) {
		for ($i = 0; $i < $n; $i++) { $in->put($i); if ($out->take() !== $i + 1) throw new Exception('wrong answer'); }
	});
	$in->close();
	$server->join();
}
