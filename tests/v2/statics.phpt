--TEST--
Static members are available inside threads (bug 19)
--FILE--
<?php
class TestThread extends Thread {
    static $static = "pthreads rocks!";

    public function run() { var_dump(self::$static); }
}

$thread = new TestThread();
$thread->start();
$thread->join();
?>
--EXPECT--
string(15) "pthreads rocks!"
