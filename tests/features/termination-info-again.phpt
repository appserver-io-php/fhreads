--TEST--
A task that fails twice reports the last failure
--FILE--
<?php
error_reporting(0);
class F extends Threaded {
    public $n = 0;
    public function run() { if (++$this->n < 3) throw new Exception("failure {$this->n}"); }
}
$f = new F;
for ($i = 0; $i < 3; $i++) {
    $w = new Worker;
    $w->start();
    $w->stack($f);
    $w->shutdown();
    var_dump($f->isTerminated(), $f->getTerminationInfo()['message'] ?? null);
}
?>
--EXPECT--
bool(true)
string(9) "failure 1"
bool(true)
string(9) "failure 2"
bool(false)
NULL
