--TEST--
Stress: bounded queues, notify() only when a queue stops being empty or full, more threads than cores
--FILE--
<?php
/* A lost wake-up or a notify() that reaches the wrong thread ends in a deadlock. */
const PAIRS = 24;
const ITEMS = 1500;

class Producer extends Thread {
    public function __construct(public $queue, public $limit) {}
    public function run() {
        $limit = $this->limit;
        for ($i = 1; $i <= ITEMS; $i++) {
            $this->queue->synchronized(function ($q) use ($i, $limit) {
                while (count($q) >= $limit) $q->wait();
                $q[] = $i;
                if (count($q) === 1) $q->notify();
            }, $this->queue);
        }
    }
}
class Consumer extends Thread {
    public $sum = 0;
    public function __construct(public $queue, public $limit) {}
    public function run() {
        $limit = $this->limit;
        $sum = 0;
        for ($i = 0; $i < ITEMS; $i++) {
            $sum += $this->queue->synchronized(function ($q) use ($limit) {
                while (!count($q)) $q->wait();
                $item = $q->shift();
                if (count($q) === $limit - 1) $q->notify();
                return $item;
            }, $this->queue);
        }
        $this->sum = $sum;
    }
}
foreach ([[1, 1], [1, 100], [4, 3], [PAIRS, 1], [PAIRS, 10]] as [$pairs, $limit]) {
    $queue = new Threaded;
    $threads = [];
    for ($i = 0; $i < $pairs; $i++) {
        $threads[] = new Consumer($queue, $limit);
        $threads[] = new Producer($queue, $limit);
    }
    foreach ($threads as $t) $t->start();
    $sum = 0;
    foreach ($threads as $t) {
        $t->join();
        if ($t instanceof Consumer) $sum += $t->sum;
    }
    var_dump($sum === $pairs * ITEMS * (ITEMS + 1) / 2, count($queue), $queue->isWaiting());
}
?>
--EXPECT--
bool(true)
int(0)
bool(false)
bool(true)
int(0)
bool(false)
bool(true)
int(0)
bool(false)
bool(true)
int(0)
bool(false)
bool(true)
int(0)
bool(false)
