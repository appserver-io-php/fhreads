--TEST--
Closures inside the thread class with PTHREADS_INHERIT_NONE
--FILE--
<?php
class Test extends Thread {
    public function run() {
        $this->synchronized(function () {
            echo "OK\n";
        });
    }
}

$test = new Test();
$test->start(PTHREADS_INHERIT_NONE);
$test->join();
?>
--EXPECT--
OK
