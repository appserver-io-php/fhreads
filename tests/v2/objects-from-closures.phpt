--TEST--
Threaded::from() for Thread, Collectable and with a constructor
--FILE--
<?php
$threaded = Thread::from(function () {
    $this->test = "hello";
    var_dump($this instanceof Thread, $this->test);
});

$threaded->start();
$threaded->join();

$pool = new Pool(1);
$pool->submit(Collectable::from(function () {
    var_dump($this instanceof Collectable, $this->isGarbage());
}));
$pool->shutdown();

$test = new Threaded();

$threaded = Thread::from(function () {
    var_dump($this->test);
}, function ($test) {
    $this->test = $test;
}, array($test));

var_dump($threaded->test === $test);
$threaded->start();
$threaded->join();
?>
--EXPECTF--
bool(true)
string(5) "hello"
bool(true)
bool(false)
bool(true)
object(Threaded)#%d (0) {
}
