--TEST--
Task class declared after the worker was started
--FILE--
<?php
$worker = new \Worker();
$worker->start();

interface A {}
class task extends Threaded implements A {
    public function run() {
        var_dump($this instanceof A);
    }
}

$worker->stack(new task());
while ($worker->collect()) {
    usleep(100);
}
$worker->shutdown();
?>
--EXPECT--
bool(true)
