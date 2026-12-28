--TEST--
Appending to an object the other thread is holding
--FILE--
<?php
class Test extends Threaded
{
    private $prop;
}

$thread = new class extends Thread {
    public $test;
    public $alive;

    public function __construct()
    {
        $this->test = new Test();
        $this->alive = true;
    }

    public function run()
    {
        $this->synchronized(function () {
            $this[] = $this->test;
            $this->notify();
            while ($this->alive) {
                $this->wait();
            }
        });
    }
};
$thread->start();

$thread->synchronized(function () use ($thread) {
    while (!isset($thread[0])) {
        $thread->wait();
    }
    while (count($thread[0]) <= 32) {
        $thread[0][] = new Threaded();
    }
    $thread->alive = false;
    $thread->notify();
});
$thread->join();
var_dump(count($thread->test), $thread->test[31] instanceof Threaded);
?>
--EXPECT--
int(33)
bool(true)
