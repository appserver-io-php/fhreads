--TEST--
Worker::stack() keeps an object without any other reference
--FILE--
<?php
class T extends Threaded {
    public function run() {
        printf("OK");
    }
}

class W extends Worker {
    public function run() {}
}

$t = new W();
$t->start();
$t->stack(new T());
$t->shutdown();
?>
--EXPECT--
OK
