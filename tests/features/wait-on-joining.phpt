--TEST--
wait() on a thread that is being joined, but is still running
--FILE--
<?php
class T extends Thread {
    public $waiting = false, $value = 0;
    public function run() {
        while (!$this->isWaiting()) usleep(100);
        $this->synchronized(function () { $this->value = 1; $this->notify(); });
        usleep(10000);
    }
}
class W extends Thread {
    public $t;
    public function __construct($t) { $this->t = $t; }
    public function run() {
        while (!$this->t->isJoined()) usleep(100);
        var_dump($this->t->synchronized(fn() => $this->t->wait()), $this->t->value);
    }
}
$t = new T;
$t->start();
$w = new W($t);
$w->start();
$t->join();
$w->join();
var_dump($t->wait());
?>
--EXPECT--
bool(true)
int(1)
bool(false)
