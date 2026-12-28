--TEST--
unstack() with a task, getStacked()
--FILE--
<?php
class Task extends Threaded {
    public $n;
    public function __construct($n) { $this->n = $n; }
    public function run() { echo "task {$this->n}\n"; }
}
$w = new Worker;
$tasks = [];
for ($i = 0; $i < 4; $i++) {
    $w->stack($tasks[$i] = new Task($i));
}
$w->unstack($tasks[1]);
var_dump($w->getStacked());
$w->unstack($tasks[1]);
var_dump($w->getStacked());
$w->start();
$w->shutdown();
?>
--EXPECT--
int(3)
int(3)
task 0
task 2
task 3
