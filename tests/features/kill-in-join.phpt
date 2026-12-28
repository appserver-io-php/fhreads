--TEST--
kill() reaches a thread that is joining another one
--FILE--
<?php
class B extends Thread {
    public $m;
    public function __construct($m) { $this->m = $m; }
    public function run() { $this->m->wait(); echo "not reached\n"; }
}
class A extends Thread {
    public $m;
    public function __construct($m) { $this->m = $m; }
    public function run() {
        $b = new B($this->m);
        $b->start();
        $b->join();
        while (true) usleep(1000);
    }
}
$m = new Threaded;
$a = new A($m);
$a->start();
while (!$m->isWaiting()) usleep(100);
usleep(10000);
var_dump($a->kill(), $a->join());
?>
--EXPECT--
bool(true)
bool(true)
