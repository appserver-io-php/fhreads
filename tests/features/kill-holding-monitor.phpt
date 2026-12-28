--TEST--
kill() by the owner of the monitor the thread waits on, and by somebody its owner waits for
--FILE--
<?php
class V extends Thread {
    public $m;
    public function __construct($m) { $this->m = $m; }
    public function run() { $this->m->synchronized(fn() => $this->m->wait()); }
}
class H extends Thread {
    public $a, $b, $ready = false;
    public function __construct($a, $b) { $this->a = $a; $this->b = $b; }
    public function run() {
        $this->b->synchronized(function () {
            $this->ready = true;
            usleep(50000);
            $this->a->synchronized(fn() => 1);
        });
    }
}
$m = new Threaded;
$t = new V($m);
$t->start();
while (!$m->isWaiting()) usleep(100);
$m->synchronized(fn() => $t->kill());
var_dump($t->join());

$a = new Threaded;
$b = new Threaded;
$v = new V($b);
$v->start();
while (!$b->isWaiting()) usleep(100);
$h = new H($a, $b);
$a->synchronized(function () use ($v, $h) {
    $h->start();
    while (!$h->ready) usleep(100);
    var_dump($v->kill());
});
var_dump($h->join(), $v->join());
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
