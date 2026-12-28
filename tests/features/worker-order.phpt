--TEST--
A worker executes run() and then its tasks in order
--FILE--
<?php
class W extends Worker {
    public $prepared;
    public function run() {
        echo "worker run\n";
        $this->prepared = 'prepared';
    }
}
class Task extends Threaded {
    public $n;
    public function __construct($n) { $this->n = $n; }
    public function run() {
        echo $this->n, ' ', $this->worker->prepared, ' ', (int) ($this->worker === Thread::getCurrentThread()), ' ', (int) $this->isRunning(), "\n";
    }
}
$w = new W;
/* before and after start() */
var_dump($w->stack(new Task(1)), $w->stack(new Task(2)), $w->getStacked());
$w->start();
for ($i = 3; $i <= 5; $i++) {
    $w->stack(new Task($i));
}
$before = $w->isShutdown();
$result = $w->shutdown();
var_dump($before, $result, $w->isShutdown());
?>
--EXPECT--
int(1)
int(2)
int(2)
worker run
1 prepared 1 1
2 prepared 1 1
3 prepared 1 1
4 prepared 1 1
5 prepared 1 1
bool(false)
bool(true)
bool(true)
