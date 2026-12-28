--TEST--
Identity of Threaded objects inside an array member
--FILE--
<?php
class Test extends Thread {
    public $args;

    public function __construct(Threaded ...$args) {
        $this->args = $args;
    }

    public function run() {
        var_dump($this->args[0] === $this->args[1]);
    }
}

$a = new Threaded();
$b = new Threaded();

$test = new Test($a, $b);
$test->start();
$test->join();

$test = new Test($a, $a);
$test->start();
$test->join();
?>
--EXPECT--
bool(false)
bool(true)
