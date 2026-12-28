--TEST--
Fhreads\Queue: synchronized(), wait() and notify() work and have nothing to do with put() and take()
--FILE--
<?php
class T extends Thread {
    public function __construct(public $queue) {}
    public function run() {
        $q = $this->queue;
        /* does not need the monitor that the main thread holds */
        $q->put($q->take() + 1);
        $q->synchronized(function () use ($q) { $q->put('notified'); $q->notify(); });
    }
}
$q = new Fhreads\Queue;
$t = new T($q);
$t->start();
$q->synchronized(function () use ($q, $t) {
    $q->put(1);
    while (count($q) !== 1 || $q[array_key_first((array) $q)] !== 2) usleep(100);
    var_dump($q->take());
    while (!count($q)) $q->wait();
    var_dump($q->take());
    var_dump($q->wait(1000));
});
$t->join();
?>
--EXPECT--
int(2)
string(8) "notified"
bool(false)
