--TEST--
Stress: a pool with 10000 tasks
--FILE--
<?php
class Task extends Threaded {
    public $n;
    public $result;
    public function __construct($n) { $this->n = $n; }
    public function run() {
        $this->result = $this->n * 2;
    }
}
$pool = new Pool(16);
$sum = $count = 0;
$collector = function ($task) use (&$sum, &$count) {
    if ($task->result === null) {
        return false;
    }
    $sum += $task->result;
    $count++;
    return true;
};
for ($i = 0; $i < 10000; $i++) {
    $pool->submit(new Task($i));
    if ($i % 1000 === 999) {
        $pool->collect($collector);
    }
}
$pool->shutdown();
$pool->collect($collector);
var_dump($count, $sum);
?>
--EXPECT--
int(10000)
int(99990000)
