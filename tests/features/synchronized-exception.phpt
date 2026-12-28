--TEST--
An exception inside synchronized() releases the monitor
--FILE--
<?php
class T extends Thread {
    public $shared;

    public function run() {
        $this->shared->synchronized(function () {
            echo "thread is inside\n";
        });
    }
}
$shared = new Threaded;
try {
    $shared->synchronized(function () use ($shared) {
        $shared->synchronized(function () {
            throw new LogicException('inside');
        });
    });
} catch (LogicException $e) {
    var_dump($e->getMessage());
}
$t = new T;
$t->shared = $shared;
$t->start();
$t->join();
?>
--EXPECT--
string(6) "inside"
thread is inside
