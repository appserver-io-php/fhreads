--TEST--
kill() interrupts Cond::wait()
--FILE--
<?php
class T extends Thread {
    public $c, $m, $ready = false;
    public function __construct($c, $m) { $this->c = $c; $this->m = $m; }
    public function run() {
        Mutex::lock($this->m);
        $this->ready = true;
        try {
            Cond::wait($this->c, $this->m);
            while (true) usleep(1000);
        } finally {
            Mutex::unlock($this->m);
        }
    }
}
$c = Cond::create();
$m = Mutex::create();
for ($i = 0; $i < 20; $i++) {
    $t = new T($c, $m);
    $t->start();
    if ($i % 2) { /* also try it before it waits */
        while (!$t->ready) usleep(100);
        Mutex::lock($m);
        Mutex::unlock($m);
    }
    $t->kill();
    $t->join();
    Mutex::trylock($m); /* finally does not run after kill() */
    try { Mutex::unlock($m); } catch (RuntimeException) { $m = Mutex::create(); }
}
echo "ok\n";
?>
--EXPECT--
ok
