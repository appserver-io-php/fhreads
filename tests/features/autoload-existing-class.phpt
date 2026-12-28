--TEST--
An object of a class unknown to the receiver does not need its autoloader
--FILE--
<?php
spl_autoload_register(function ($class) {
    echo "autoload $class\n";
});
class T extends Thread {
    public $object;
    public function run() {
        eval('class Late { public $n = 1; public function inc() { return ++$this->n; } }');
        $this->object = new Late;
    }
}
$t = new T;
$t->start();
$t->join();
var_dump($t->object->inc());
?>
--EXPECT--
autoload Late
int(2)
