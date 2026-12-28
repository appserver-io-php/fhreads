--TEST--
Object of an anonymous class stored by one thread and read by another
--FILE--
<?php
$t = new class extends Thread {
    public $object;

    public function run() {
        $this->object = new class(5) {
            public function __construct(private int $n) {}
            public function square() { return $this->n ** 2; }
        };
    }
};
$t->start();
$t->join();
var_dump($t->object->square());
?>
--EXPECT--
int(25)
