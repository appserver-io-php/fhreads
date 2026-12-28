--TEST--
Pool::resize()
--FILE--
<?php
class Task extends Threaded {
    public $done = false;
    public function run() { $this->done = true; }
}
class MyPool extends Pool {
    public function workers() { return count($this->workers); }
}
$pool = new MyPool(4);
$tasks = [];
$submit = function ($n) use ($pool, &$tasks) {
    $indexes = [];
    for ($i = 0; $i < $n; $i++) {
        $indexes[] = $pool->submit($tasks[] = new Task);
    }
    return implode(' ', $indexes);
};
echo $submit(4), "\n";
$pool->resize(2);
var_dump($pool->workers());
/* shutting down the workers waited for their tasks */
var_dump($tasks[2]->done, $tasks[3]->done);
echo $submit(4), "\n";
$pool->resize(3);
echo $submit(3), "\n";
var_dump($pool->workers());
$pool->shutdown();
var_dump(count(array_filter($tasks, fn($task) => $task->done)));
?>
--EXPECT--
0 1 2 3
int(2)
bool(true)
bool(true)
0 1 0 1
2 0 1
int(3)
int(11)
