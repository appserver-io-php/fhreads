--TEST--
Only the creator may start a worker
--FILE--
<?php
class Test extends Thread {
    public $worker;

    public function __construct(Worker $worker) {
        $this->worker = $worker;
    }

    public function run() {
        try {
            $this->worker->start();
        } catch (RuntimeException $e) {
            var_dump(get_class($e));
        }
    }
}

$worker = new Worker();
$test = new Test($worker);
$test->start();
$test->join();
var_dump($worker->isStarted());
?>
--EXPECT--
string(16) "RuntimeException"
bool(false)
