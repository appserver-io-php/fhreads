--TEST--
isTerminated() after a fatality
--FILE--
<?php
class TestThread extends Thread {
    public function run() {
        @i_do_not_exist();
    }
}
$test = new TestThread();
$test->start();
$test->join();
var_dump($test->isTerminated());
?>
--EXPECTF--
Fatal error: Uncaught Error: Call to undefined function i_do_not_exist() in %s:%d
Stack trace:
%A
  thrown in %s on line %d
bool(true)
