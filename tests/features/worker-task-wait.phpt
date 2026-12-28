--TEST--
The creator waits for a task with the monitor of the task
--FILE--
<?php
class Task extends Threaded {
    public $result;
    public function run() {
        $this->synchronized(function () {
            $this->result = 'done';
            $this->notify();
        });
    }
}
$w = new Worker;
$w->start();
for ($i = 0; $i < 200; $i++) {
    $task = new Task;
    $w->stack($task);
    $task->synchronized(function () use ($task) {
        while ($task->result === null) $task->wait();
    });
}
var_dump($task->result);
$w->shutdown();
?>
--EXPECT--
string(4) "done"
