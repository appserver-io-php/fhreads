--TEST--
Thread::detach()
--FILE--
<?php
class ThreadTest extends Thread {
    public $done;
    public $finished;

    public function __construct($finished) {
        $this->finished = $finished;
    }

    public function run() {
        $this->finished->synchronized(function ($finished) {
            $finished->done = true;
            $finished->notify();
        }, $this->finished);
    }
}

$finished = new Threaded();
$thread = new ThreadTest($finished);
$thread->start();
var_dump($thread->detach());
$finished->synchronized(function ($finished) {
    while (!isset($finished->done)) {
        $finished->wait();
    }
    var_dump($finished->done);
}, $finished);
?>
--EXPECT--
bool(true)
bool(true)
