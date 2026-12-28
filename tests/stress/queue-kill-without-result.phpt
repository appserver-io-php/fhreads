--TEST--
kill(): put() and take() without a time limit do not return "no room" or "closed and empty" to a thread that goes on
--FILE--
<?php
/* The queue is never closed, so there is only one thing they can ever return. */
class Producer extends Thread {
    public function __construct(public $queue, public $wrong) {}
    public function run() {
        $q = $this->queue;
        $wrong = $this->wrong;
        while (true) if ($q->put(1) !== true) $wrong->add();
    }
}
class Consumer extends Thread {
    public function __construct(public $queue, public $wrong) {}
    public function run() {
        $q = $this->queue;
        $wrong = $this->wrong;
        while (true) if ($q->take() === null) $wrong->add();
    }
}
$wrong = new Fhreads\Atomic;
for ($i = 0; $i < 20000; $i++) {
    $q = new Fhreads\Queue(1);
    $p = new Producer($q, $wrong);
    $c = new Consumer($q, $wrong);
    $p->start();
    $c->start();
    usleep($i % 50);
    $p->kill();
    $c->kill();
    $p->join();
    $c->join();
}
var_dump($wrong->get());
?>
--EXPECT--
int(0)
