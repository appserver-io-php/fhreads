--TEST--
Closures as members, called from both sides
--FILE--
<?php
$test = new Threaded();

$test->some = function () {
    echo "Hello Some\n";
};

class T extends Thread {
    public $test;
    public $set = false;
    public $used = false;

    public function __construct($test) {
        $this->test = $test;
    }

    public function run() {
        /* call original closure */
        $this->call($this->test->some);

        /* set new closure */
        $this->synchronized(function ($thread) {
            $thread->set = true;
            $thread->test->some = function () {
                echo "Hello World\n";
            };
            $thread->notify();
        }, $this);

        /* wait for new closure execution */
        $this->synchronized(function ($thread) {
            while (!$thread->used) {
                $thread->wait();
            }
        }, $this);
    }

    public function call(Closure $closure) {
        $closure();
    }
}

$t = new T($test);
$t->start();

/* wait for new closure */
$t->synchronized(function () use ($t) {
    while (!$t->set) {
        $t->wait();
    }
});

$some = $test->some;
$some();

$t->synchronized(function () use ($t) {
    $t->used = true;
    $t->notify();
});

$t->join();

/* the closure outlives the thread that created it */
($test->some)();
?>
--EXPECT--
Hello Some
Hello World
Hello World
