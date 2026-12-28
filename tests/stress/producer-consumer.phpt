--TEST--
Stress: producers and consumers with shift(), wait() and notify()
--FILE--
<?php
class Queue extends Threaded {
    public function push($item) {
        $this->synchronized(function () use ($item) {
            $this[] = $item;
            $this->notifyOne();
        });
    }
    public function take() {
        return $this->synchronized(function () {
            while (!count($this)) {
                $this->wait();
            }
            return $this->shift();
        });
    }
}
class Producer extends Thread {
    public $queue;
    public $id;
    public $sum;
    public function __construct($queue, $id) {
        $this->queue = $queue;
        $this->id = $id;
    }
    public function run() {
        $sum = 0;
        for ($i = 0; $i < 5000; $i++) {
            $text = str_repeat(chr(97 + $i % 26), $i % 300) . "{$this->id}:$i";
            $crc = crc32($text);
            $sum += $crc;
            $this->queue->push([$text, $crc]);
        }
        $this->sum = $sum;
    }
}
class Consumer extends Thread {
    public $queue;
    public $sum;
    public $n;
    public $bad;
    public function __construct($queue) { $this->queue = $queue; }
    public function run() {
        $sum = $n = $bad = 0;
        while ($item = $this->queue->take()) {
            $bad += crc32($item[0]) !== $item[1];
            $sum += $item[1];
            $n++;
        }
        $this->sum = $sum;
        $this->n = $n;
        $this->bad = $bad;
    }
}
$queue = new Queue;
$producers = $consumers = [];
for ($i = 0; $i < 8; $i++) {
    $consumers[$i] = new Consumer($queue);
    $consumers[$i]->start();
    $producers[$i] = new Producer($queue, $i);
    $producers[$i]->start();
}
$produced = $consumed = $n = $bad = 0;
foreach ($producers as $producer) {
    $producer->join();
    $produced += $producer->sum;
}
foreach ($consumers as $consumer) $queue->push(false);
foreach ($consumers as $consumer) {
    $consumer->join();
    $consumed += $consumer->sum;
    $n += $consumer->n;
    $bad += $consumer->bad;
}
var_dump($produced === $consumed, $n, $bad, count($queue));
?>
--EXPECT--
bool(true)
int(40000)
int(0)
int(0)
