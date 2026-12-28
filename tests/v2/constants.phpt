--TEST--
Constants of internal classes (bug 19)
--FILE--
<?php
class TestThread extends Thread {
    public function run() { printf("%s\n", DateTime::ISO8601); }
}

$thread = new TestThread();
$thread->start();
$thread->join();
?>
--EXPECT--
Y-m-d\TH:i:sO
