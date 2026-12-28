--TEST--
Finished tasks are destroyed with their worker, even if they were let go after they had run
--FILE--
<?php
class Task extends Threaded {
    public function __construct(public $ran, public $destroyed) {}
    public function run() { $this->ran->put(true); }
    public function __destruct() { $this->destroyed->add(); }
}
class Stacker extends Thread {
    public function __construct(public $destroyed) {}
    public function run() {
        /* the temporary object lives until stack() has returned */
        for ($i = 0; $i < 200; $i++) {
            $ran = new Fhreads\Queue;
            $w = new Worker;
            $w->start();
            for ($n = 0; $n < 5; $n++) $w->stack(new Task($ran, $this->destroyed));
            if ($i % 2) for ($n = 0; $n < 5; $n++) $ran->take();
            $w->shutdown();
            unset($w);
        }
    }
}
$destroyed = new Fhreads\Atomic;
$threads = [];
for ($i = 0; $i < 4; $i++) { $threads[$i] = new Stacker($destroyed); $threads[$i]->start(); }
foreach ($threads as $t) $t->join();
var_dump($destroyed->get());
?>
--EXPECT--
int(4000)
