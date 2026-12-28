--TEST--
Cycles that global variables or a worker's task list still know are destroyed at the end
--FILE--
<?php
class Node extends Threaded {
    public $other;
    public $name;
    public function __construct($name) { $this->name = $name; }
    public function __destruct() { echo "destroyed\n"; }
}
class Task extends Threaded {
    public $worker;
    public function run() {}
    public function __destruct() { echo "task destroyed\n"; }
}
$list = [new Node('a'), new Node('b')];
$list[0]->other = $list[1];
$list[1]->other = $list[0];

/* never started: the worker's queue is the only owner of a task that refers to it */
$worker = new Worker;
$task = new Task;
$task->worker = $worker;
$worker->stack($task);
unset($task, $worker);
echo gc_collect_cycles() > 0 ? "collected\n" : "not collected\n";
echo "end\n";
?>
--EXPECT--
task destroyed
collected
end
destroyed
destroyed
