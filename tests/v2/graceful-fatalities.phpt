--TEST--
State after a fatality inside a thread
--FILE--
<?php
class TestThread extends Thread {
    public function run() {
        echo @MY::$FATAL;
    }
}
$test = new TestThread();
$test->start();
$test->join();
var_dump($test->isRunning());
var_dump($test->isTerminated());
?>
--EXPECTF--
Fatal error: Uncaught Error: Class "MY" not found in %s:%d
Stack trace:
%A
  thrown in %s on line %d
bool(false)
bool(true)
