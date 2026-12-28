--TEST--
Two threads refer to each other
--FILE--
<?php
class ThreadTesting extends Thread {
    public $other;
    public $done;

    public function setOther($other) {
        $this->other = $other;
    }
    public function run() {
        $this->done = true;
        $this->notify();
    }
}

class ThreadTest extends Thread {
    public $other;
    public $done;

    public function setOther($other) {
        $this->other = $other;
    }
    public function run() {
        $this->done = true;
        $this->notify();
    }
}

$threads[0] = new ThreadTesting();
$threads[1] = new ThreadTest();
$threads[0]->setOther($threads[1]);
$threads[1]->setOther($threads[0]);
foreach ($threads as $thread) {
    $thread->start();
}
foreach ($threads as $thread) {
    $thread->synchronized(function () use ($thread) {
        if (!$thread->done) {
            var_dump($thread->wait());
        } else {
            var_dump($thread->done);
        }
    });
}
foreach ($threads as $thread) {
    $thread->join();
}
var_dump($threads[0]->other === $threads[1], $threads[1]->other->other === $threads[1]);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
