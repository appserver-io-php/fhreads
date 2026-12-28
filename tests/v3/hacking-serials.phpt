--TEST--
Plain object with a Worker inside, stored in a task
--FILE--
<?php
class Wrapper {
    public $worker;

    public function __construct() {
        $this->worker = new Worker;
        $this->worker->start();
    }

    public function stack(Threaded $work) {
        $this->worker->stack($work);
    }

    public function shutdown() {
        $this->worker->shutdown();
    }
}

class Work extends Threaded {
    public $wrapper;

    public function __construct(Wrapper $wrapper) {
        $this->wrapper = $wrapper;
    }

    public function stack() {
        $this->wrapper->stack($this);
    }

    public function run() {
        echo "Foo\n";
    }
}
$wrapper = new Wrapper;
$work = new Work($wrapper);
$work->stack();
$wrapper->shutdown();
?>
--EXPECT--
Foo
