--TEST--
Only the creator may shut down a worker
--FILE--
<?php
class Test extends Thread {
    public $worker;

    public function __construct(Worker $worker) {
        $this->worker = $worker;
    }

    public function run() {
        try {
            $this->worker->shutdown();
        } catch (RuntimeException $e) {
            var_dump(get_class($e));
        }
    }
}

$worker = new Worker();
$worker->start();
$test = new Test($worker);
$test->start();
$test->join();
var_dump($worker->isShutdown(), $worker->shutdown());
?>
--EXPECT--
string(16) "RuntimeException"
bool(false)
bool(true)
