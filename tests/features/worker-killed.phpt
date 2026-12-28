--TEST--
A killed worker accepts no more tasks and collect() comes to an end
--FILE--
<?php
class J extends Threaded { public $done = false; public function run() { $this->done = true; } }
$w = new Worker;
$w->start();
$w->kill();
$j = new J;
try { $w->stack($j); } catch (RuntimeException $e) { echo get_class($e), "\n"; }
$w->shutdown();
while ($w->collect()) usleep(1000);
var_dump($j->done);
?>
--EXPECT--
RuntimeException
bool(false)
