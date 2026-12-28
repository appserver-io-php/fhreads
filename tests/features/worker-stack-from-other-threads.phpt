--TEST--
stack() from several threads
--FILE--
<?php
class Task extends Threaded {
    public $sum;
    public $n;
    public function __construct($sum, $n) {
        $this->sum = $sum;
        $this->n = $n;
    }
    public function run() {
        /* only the worker writes */
        $this->sum->n = $this->sum->n + $this->n;
    }
}
class Producer extends Thread {
    public $worker;
    public $sum;
    public function __construct($worker, $sum) {
        $this->worker = $worker;
        $this->sum = $sum;
    }
    public function run() {
        for ($i = 1; $i <= 100; $i++) {
            $this->worker->stack(new Task($this->sum, $i));
        }
    }
}
$sum = new Threaded;
$sum->n = 0;
$w = new Worker;
$w->start();
$producers = [];
for ($i = 0; $i < 4; $i++) {
    $producers[$i] = new Producer($w, $sum);
    $producers[$i]->start();
}
foreach ($producers as $producer) $producer->join();
$w->shutdown();
var_dump($sum->n);
?>
--EXPECT--
int(20200)
