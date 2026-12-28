--TEST--
count() does not show what another thread has only half done between lock() and unlock()
--FILE--
<?php
class Writer extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        $o = $this->o;
        while (!isset($this->control['stop'])) {
            for ($i = 0; $i < 1000; $i++) {
                $o->lock(); $o[] = 1; $o[] = 2; $o->unlock();
                $o->lock(); $o->shift(); $o->shift(); $o->unlock();
            }
        }
    }
}
class Reader extends Thread {
    public $odd = 0;
    public function __construct(public $o) {}
    public function run() {
        $o = $this->o;
        $odd = 0;
        $end = hrtime(true) + 4e9;
        while (!$odd && hrtime(true) < $end) {
            for ($i = 0; $i < 1000; $i++) $odd += count($o) & 1;
        }
        $this->odd = $odd;
    }
}
$control = new Threaded;
$pairs = [];
for ($i = 0; $i < 4; $i++) {
    $o = new Volatile;
    ($w = new Writer($o, $control))->start();
    ($r = new Reader($o))->start();
    $pairs[] = [$w, $r];
}
$odd = 0;
foreach ($pairs as [$w, $r]) { $r->join(); $odd += $r->odd; }
$control['stop'] = true;
foreach ($pairs as [$w, $r]) $w->join();
var_dump($odd);
?>
--EXPECT--
int(0)
