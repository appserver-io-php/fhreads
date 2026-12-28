--TEST--
Pool copes with references and foreign values in $workers
--FILE--
<?php
class P extends Pool {
    public function refs() { foreach ($this->workers as &$w) $w->isRunning(); }
    public function spoil() { $this->workers = ['abc']; }
}
$p = new P(1);
$p->submit(new Threaded);
$p->refs();
var_dump($p->submit(new Threaded));
$p->shutdown();
$p = new P(1);
$p->spoil();
try { $p->submit(new Threaded); } catch (RuntimeException $e) { echo $e->getMessage(), "\n"; }
?>
--EXPECT--
int(0)
the selected element of the Pool is not a Worker
