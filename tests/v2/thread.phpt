--TEST--
Basic threading
--FILE--
<?php
class ThreadTest extends Thread {
    public function run() {
        /* nothing to do */
    }
}
$thread = new ThreadTest();
var_dump($thread->start());
var_dump($thread->join());
?>
--EXPECT--
bool(true)
bool(true)
