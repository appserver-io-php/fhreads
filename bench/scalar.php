<?php
/* One shared integer. For parallel and Swoole that is an object with a single value,
 * for the others a member. Only the increment of Swoole is atomic, all the others
 * would need the lock of counter.php for that. */
require __DIR__ . '/lib.php';

if (impl('parallel')) {
	$s = new parallel\Sync(1);
	bench_ns('scalar_read', function ($n) use ($s) {
		for ($i = 0; $i < $n; $i++) { $x = $s->get(); $x = $s->get(); $x = $s->get(); $x = $s->get(); $x = $s->get(); }
	}, 5);
	bench_ns('scalar_write', function ($n) use ($s) {
		for ($i = 0; $i < $n; $i++) { $s->set($i); $s->set($i); $s->set($i); $s->set($i); $s->set($i); }
	}, 5);
	bench_ns('scalar_increment', function ($n) use ($s) {
		for ($i = 0; $i < $n; $i++) for ($j = 0; $j < 5; $j++) $s->set($s->get() + 1);
	}, 5);
	return;
}
if (impl('swoole')) {
	$a = new Swoole\Thread\Atomic\Long(1);
	bench_ns('scalar_read', function ($n) use ($a) {
		for ($i = 0; $i < $n; $i++) { $x = $a->get(); $x = $a->get(); $x = $a->get(); $x = $a->get(); $x = $a->get(); }
	}, 5);
	bench_ns('scalar_write', function ($n) use ($a) {
		for ($i = 0; $i < $n; $i++) { $a->set($i); $a->set($i); $a->set($i); $a->set($i); $a->set($i); }
	}, 5);
	bench_ns('scalar_increment', function ($n) use ($a) {
		for ($i = 0; $i < $n; $i++) { $a->add(); $a->add(); $a->add(); $a->add(); $a->add(); }
	}, 5);
	return;
}

$o = new BShared;
bench_ns('scalar_read', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $x = $o->int; $x = $o->int; $x = $o->int; $x = $o->int; $x = $o->int; }
}, 5);
bench_ns('scalar_write', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $o->int = $i; $o->int = $i; $o->int = $i; $o->int = $i; $o->int = $i; }
}, 5);

class BCounter extends BShared {
	public function loop(int $n): void {
		for ($i = 0; $i < $n; $i++) { $this->int++; $this->int++; $this->int++; $this->int++; $this->int++; }
	}
}
$c = new BCounter;
bench_ns('scalar_increment', $c->loop(...), 5);
