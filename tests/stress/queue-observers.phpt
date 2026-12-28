--TEST--
Stress: Fhreads\Queue is counted, copied, walked through and collected while others use it
--FILE--
<?php
class Node extends Threaded { public $queue; public $n; }
class Producer extends Thread {
    public function __construct(public $queue, public $n) {}
    public function run() {
        $q = $this->queue;
        for ($i = 1; $i <= $this->n; $i++) {
            $o = new Node;
            $o->n = $i;
            $o->queue = $q; /* a cycle as long as it is in there */
            $q->put($o);
        }
    }
}
class Consumer extends Thread {
    public $sum;
    public function __construct(public $queue) {}
    public function run() { for ($sum = 0; $o = $this->queue->take(); ) $sum += $o->n; $this->sum = $sum; }
}
class Observer extends Thread {
    public $errors = 0, $rounds = 0;
    public function __construct(public $queue, public $done, public $limit) {}
    public function run() {
        $q = $this->queue; $done = $this->done; $limit = $this->limit;
        do {
            if (count($q) > $limit) $this->errors++;
            $c = clone $q;
            $n = count($c);
            foreach ($c as $o) { $n--; if (!($o instanceof Node)) $this->errors++; }
            if ($n || count((array) $q) > $limit) $this->errors++;
            while ($c->take(0));
            if (count($c)) $this->errors++;
            gc_collect_cycles();
            $this->rounds++;
        } while (!$done->get());
    }
}
foreach ([4, 200] as $limit) {
    $q = new Fhreads\Queue($limit);
    $done = new Fhreads\Atomic;
    $producers = $consumers = $observers = [];
    for ($i = 0; $i < 3; $i++) {
        ($producers[] = new Producer($q, 4000))->start();
        ($consumers[] = new Consumer($q))->start();
        ($observers[] = new Observer($q, $done, $limit))->start();
    }
    foreach ($producers as $t) $t->join();
    $q->close();
    $sum = 0;
    foreach ($consumers as $t) { $t->join(); $sum += $t->sum; }
    $done->set(1);
    foreach ($observers as $t) { $t->join(); if ($t->errors || !$t->rounds) echo "errors: $t->errors in $t->rounds rounds\n"; }
    var_dump($sum === 3 * 4000 * 4001 / 2);
}
?>
--EXPECT--
bool(true)
bool(true)
