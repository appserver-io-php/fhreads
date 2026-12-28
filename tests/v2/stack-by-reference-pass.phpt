--TEST--
Worker::stack() with a referenced object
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
$o = new T();
$t->stack($o);
$t->shutdown();
?>
--EXPECT--
OK
