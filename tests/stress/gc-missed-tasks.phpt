--TEST--
Cycles are found if the last reference from outside belonged to a task or a running thread
--FILE--
<?php
class Counter extends Threaded { public $n = 0; }
class Task extends Threaded {
    public $self;
    public function __construct(public $counter) { $this->self = $this; }
    public function run() {}
    public function __destruct() {
        $this->counter->synchronized(function ($c) { $c->n++; }, $this->counter);
    }
}
$rounds = getenv('FH_VARIANT') === 'tsan' ? 5 : 30;
$counter = new Counter;
for ($i = 0; $i < $rounds; $i++) {
    $workers = [];
    for ($k = 0; $k < 4; $k++) {
        $workers[$k] = new Worker;
        $workers[$k]->start();
        $workers[$k]->collect();        /* finished tasks wait for collect() */
    }
    for ($j = 0; $j < 40; $j++) {
        $workers[$j % 4]->stack(new Task($counter));
        if ($j % 10 == 5) gc_collect_cycles();
    }
    foreach ($workers as $w) {
        while ($w->collect()) usleep(20);
        $w->shutdown();
    }
    unset($workers, $w);
    while (gc_collect_cycles());
}
while (gc_collect_cycles());
var_dump($counter->n === $rounds * 40);
?>
--EXPECT--
bool(true)
