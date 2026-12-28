--TEST--
Stress: Fhreads\Queue: timeouts, kill() and close() at the moment of the wake-up lose nothing
--FILE--
<?php
class Taker extends Thread {
    public $n = 0;
    public function __construct(public $queue, public $timeout) {}
    public function run() {
        $q = $this->queue; $timeout = $this->timeout;
        for ($n = 0; ; ) {
            if ($q->take($timeout) === null) break;
            $n++;
        }
        $this->n = $n;
    }
}
class Endless extends Thread {
    public function __construct(public $queue, public $put) {}
    public function run() { while ($this->put ? $this->queue->put(1) : $this->queue->take() !== null); }
}
class Putter extends Thread {
    public $n = 0, $closed = false;
    public function __construct(public $queue, public $timeout) {}
    public function run() {
        $q = $this->queue; $timeout = $this->timeout;
        /* no local variable: the tracing JIT of PHP 8.6.1 loses its value, also with SplQueue::dequeue() */
        $n = new Fhreads\Atomic;
        try {
            for (;;) if ($q->put(1, $timeout)) $n->add();
        } catch (RuntimeException $e) {
            $this->closed = true;
        }
        $this->n = $n->get();
    }
}
/* close() while both sides are busy or wait: what was put is taken */
$bad = 0;
for ($round = 0; $round < 60; $round++) {
    $q = new Fhreads\Queue($round % 3 + 1);
    $takers = $putters = [];
    for ($i = 0; $i < 4; $i++) {
        ($takers[] = new Taker($q, null))->start();
        ($putters[] = new Putter($q, $i % 2 ? null : 30))->start();
    }
    usleep($round * 20);
    $q->close();
    $in = $out = 0;
    foreach ($putters as $t) { $t->join(); $in += $t->n; if (!$t->closed) $bad++; }
    foreach ($takers as $t) { $t->join(); $out += $t->n; }
    if ($in !== $out || count($q)) $bad++;
}
var_dump($bad);

/* A killed thread may take one element along, but not the wake-up of another one. */
$bad = 0;
for ($round = 0; $round < 40; $round++) {
    $q = new Fhreads\Queue(2);
    $victims = [];
    for ($i = 0; $i < 6; $i++) ($victims[] = new Endless($q, $i % 2 === 0))->start();
    ($putter = new Putter($q, null))->start();
    ($taker = new Taker($q, null))->start();
    usleep($round * 10);
    foreach ($victims as $t) $t->kill();
    foreach ($victims as $t) $t->join();
    /* the two others go on */
    for ($i = 0; $i < 50; $i++) { $q->put(1); if ($q->take() !== 1) $bad++; }
    $q->close();
    $putter->join();
    $taker->join();
    if (count($q) || !$putter->closed) $bad++;
}
var_dump($bad);
?>
--EXPECT--
int(0)
int(0)
