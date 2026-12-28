--TEST--
Termination info after Thread::kill()
--FILE--
<?php
class TestThread extends Thread
{
    public $ready = false;

    public function run()
    {
        $this->synchronized(function () {
            $this->ready = true;
            $this->notify();
        });
        sleep(60);
    }
}

$start = time();
$t = new TestThread();
$t->start();
$t->synchronized(function () use ($t) {
    while (!$t->ready) {
        $t->wait();
    }
});
var_dump($t->kill());
$t->join();

var_dump(time() - $start < 50);
var_dump($t->isTerminated());
var_dump($t->getTerminationInfo());
?>
--EXPECTF--
bool(true)
bool(true)
bool(true)
array(%d) {
  ["scope"]=>
  string(10) "TestThread"
  ["function"]=>
  string(3) "run"
  ["file"]=>
  string(%d) "%skilled-info.php"
  ["line"]=>
  int(%d)%A
}
