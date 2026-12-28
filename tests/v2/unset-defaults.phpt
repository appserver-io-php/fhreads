--TEST--
Declared member without a default value
--FILE--
<?php
class TestThread extends Thread {
    public $default;

    public function run() {
        var_dump($this->default);
    }
}

$thread = new TestThread();
$thread->start();
$thread->join();
?>
--EXPECT--
NULL
