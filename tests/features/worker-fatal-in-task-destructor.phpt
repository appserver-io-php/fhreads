--TEST--
A fatal error in the destructor of a task that is released together with its worker
--INI--
display_errors=0
log_errors=0
--FILE--
<?php
class Task extends Threaded {
    public function __construct(public $destroyed) {}
    public function __destruct() {
        $this->destroyed->add();
        @trigger_error('fatal', E_USER_ERROR);
    }
}
class Slow extends Threaded {
    public function __construct(public $entered) {}
    public function run() { $this->entered->put(true); usleep(100000); }
}
class Outer extends Thread {
    public function __construct(public $mode, public $destroyed) {}
    public function run() {
        $w = new Worker;
        /* the store and the monitor must be released once, not twice */
        for ($i = 0; $i < 20; $i++) $w["member$i"] = str_repeat('x', 100) . $i;
        $w->synchronized(function () {});
        if ($this->mode !== 'never started') $w->start();
        if ($this->mode === 'killed') {
            $entered = new Fhreads\Queue;
            $w->stack(new Slow($entered));
            $entered->take();
        }
        for ($i = 0; $i < 3; $i++) $w->stack(new Task($this->destroyed));
        if ($this->mode === 'killed') { $w->kill(); $w->join(); }
        if ($this->mode === 'shut down') $w->shutdown();
        unset($w);
    }
}
foreach (['shut down', 'killed', 'never started'] as $mode) {
    $destroyed = new Fhreads\Atomic;
    $t = new Outer($mode, $destroyed);
    $t->start();
    $t->join();
    echo $mode, ': ', $destroyed->get(), "\n";
}
?>
--EXPECT--
shut down: 3
killed: 3
never started: 3
