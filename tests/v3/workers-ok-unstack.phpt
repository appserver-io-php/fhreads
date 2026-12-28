--TEST--
Worker::unstack() before the worker is started
--FILE--
<?php
class Task extends Threaded {
    public function run() {
        echo "must not run\n";
    }
}

$worker = new Worker();
$worker->stack(new Task);
$worker->stack(new Task);
var_dump($worker->getStacked());
$worker->unstack();
var_dump($worker->getStacked());
$worker->start();
$worker->shutdown();
?>
--EXPECT--
int(2)
int(0)
