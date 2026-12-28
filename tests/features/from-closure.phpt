--TEST--
from(): bound variables, constructor and arguments, two different closures
--FILE--
<?php
class Base extends Thread {
    public $result;
    protected function helper($x) { return "helped $x"; }
}
$shared = new Threaded;
$factor = 3;
$threads = [
    Base::from(function () use ($shared, $factor) {
        $this->result = $this->helper($factor);
        $shared[] = 1;
    }),
    Base::from(function () use ($shared) {
        $this->result = $this->a + $this->b;
        $shared[] = 2;
    }, function ($a, $b = 10) {
        $this->a = $a;
        $this->b = $b;
    }, [5]),
];
foreach ($threads as $thread) {
    var_dump($thread instanceof Base);
    $thread->start();
    $thread->join();
    var_dump($thread->result);
}
var_dump(iterator_to_array($shared) === [1, 2]);
?>
--EXPECT--
bool(true)
string(8) "helped 3"
bool(true)
int(15)
bool(true)
