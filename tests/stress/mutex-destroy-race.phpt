--TEST--
Handles of destroyed mutexes never lock their successors
--FILE--
<?php
class T extends Thread {
    public $s, $stop = false;
    public function __construct($s) { $this->s = $s; }
    public function run() {
        $s = $this->s;
        while (!$this->stop) {
            try { Mutex::lock($h = $s->h); Mutex::unlock($h); } catch (RuntimeException $e) { }
        }
    }
}
$s = new Threaded;
$s->h = Mutex::create();
$threads = [new T($s), new T($s), new T($s)];
foreach ($threads as $t) $t->start();
$end = microtime(true) + 2;
$wrong = 0;
while (microtime(true) < $end) {
    $s->h = $h = Mutex::create(true);
    try { Mutex::unlock($h, true); } catch (RuntimeException $e) { if ($e->getCode() != 16 /* EBUSY */) $wrong++; }
}
foreach ($threads as $t) $t->stop = true;
foreach ($threads as $t) $t->join();
var_dump($wrong);
?>
--EXPECT--
int(0)
