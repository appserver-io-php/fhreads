--TEST--
Stress: Fhreads\Queue with many producers and consumers: exactly once, in order, no lost wake-up
--FILE--
<?php
class Producer extends Thread {
    public function __construct(public $queue, public $id, public $n, public $mode) {}
    public function run() {
        $q = $this->queue; $id = $this->id; $n = $this->n; $mode = $this->mode;
        for ($i = 0; $i < $n; $i++) {
            $x = $id * 1000000 + $i;
            if ($mode === 1) $x = "$x"; elseif ($mode === 2) $x = [$x];
            if ($mode === 3) { while (!$q->put($x, $i % 50)); } else $q->put($x);
            if ($i % 512 === 0) usleep(50);
        }
    }
}
class Consumer extends Thread {
    public $count = 0, $sum = 0, $order = true;
    public function __construct(public $queue, public $mode, public $done) {}
    public function run() {
        $q = $this->queue; $mode = $this->mode; $done = $this->done;
        $count = $sum = 0;
        $last = [];
        for (;;) {
            if ($mode === 3) {
                if (($x = $q->take($count % 50)) === null) { if ($done->get()) break; continue; }
            } elseif (($x = $q->take()) === null) {
                break;
            }
            $x = (int) (is_array($x) ? $x[0] : $x);
            $id = intdiv($x, 1000000);
            if (isset($last[$id]) && $last[$id] >= $x) $this->order = false;
            $last[$id] = $x;
            $count++;
            $sum += $x;
        }
        $this->count = $count;
        $this->sum = $sum;
    }
}
/* producers, consumers, limit, mode (integers, strings, arrays, timeouts) */
foreach ([[1, 1, 1, 0], [1, 1, 100, 1], [8, 8, 1, 0], [8, 8, 3, 3], [16, 2, 50, 2], [2, 16, 50, 1], [12, 12, 0, 0], [24, 24, 5, 0], [6, 6, 1000, 3]] as [$p, $c, $limit, $mode]) {
    $q = new Fhreads\Queue($limit);
    $done = new Fhreads\Atomic;
    $n = intdiv(24000, $p);
    $producers = $consumers = [];
    for ($i = 0; $i < $c; $i++) ($consumers[] = new Consumer($q, $mode, $done))->start();
    for ($i = 0; $i < $p; $i++) ($producers[] = new Producer($q, $i, $n, $mode))->start();
    foreach ($producers as $t) $t->join();
    if ($mode === 3) { while (count($q)) usleep(100); $done->set(1); }
    $q->close();
    $count = $sum = 0;
    $order = true;
    foreach ($consumers as $t) { $t->join(); $count += $t->count; $sum += $t->sum; $order = $order && $t->order; }
    $expected = 0;
    for ($i = 0; $i < $p; $i++) $expected += $n * $i * 1000000 + intdiv($n * ($n - 1), 2);
    echo "$p:$c limit $limit: ", $count === $n * $p ? 'all' : "$count elements", ', ', $sum === $expected ? 'each once' : 'wrong', ', ', $order ? 'in order' : 'mixed up', "\n";
}
?>
--EXPECT--
1:1 limit 1: all, each once, in order
1:1 limit 100: all, each once, in order
8:8 limit 1: all, each once, in order
8:8 limit 3: all, each once, in order
16:2 limit 50: all, each once, in order
2:16 limit 50: all, each once, in order
12:12 limit 0: all, each once, in order
24:24 limit 5: all, each once, in order
6:6 limit 1000: all, each once, in order
