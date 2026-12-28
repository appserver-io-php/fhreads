--TEST--
stack() after shutdown() throws, a second shutdown() returns false
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Task extends Threaded {
    public function run() { echo "task\n"; }
}
$w = new Worker;
$w->start();
$w->stack(new Task);
var_dump($w->shutdown(), $w->shutdown());
echo thrown(fn() => $w->stack(new Task)), "\n";
?>
--EXPECT--
task
bool(true)
bool(false)
RuntimeException
