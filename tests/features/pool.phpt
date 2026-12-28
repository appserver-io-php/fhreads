--TEST--
Pool: round robin, submitTo(), protected members
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class W extends Worker {
    public $prefix;
    public function __construct($prefix, $suffix = '') { $this->prefix = $prefix . $suffix; }
}
class Task extends Threaded {
    public $result;
    public function run() { $this->result = $this->worker->prefix; }
}
class MyPool extends Pool {
    public function info() {
        return [count($this->workers), count($this->work), $this->size, $this->class];
    }
}
$pool = new MyPool(3, W::class, ['pre', 'fix']);
$indexes = [];
for ($i = 0; $i < 7; $i++) {
    $indexes[] = $pool->submit(new Task);
}
echo implode(' ', $indexes), "\n";
var_dump($pool->submitTo(1, $last = new Task));
echo 'submitTo(7): ', thrown(fn() => $pool->submitTo(7, new Task)) === 'nothing' ? 'accepted' : 'refused', "\n";
$pool->shutdown();
echo json_encode($pool->info()), "\n";

$results = [];
$pool->collect(function ($task) use (&$results) {
    $results[] = $task->result;
    return count($results) > 2;
});
echo implode(' ', $results), "\n";
var_dump($last->result);
echo json_encode($pool->info()), "\n";
?>
--EXPECT--
0 1 2 0 1 2 0
int(1)
submitTo(7): refused
[0,8,3,"W"]
prefix prefix prefix prefix prefix prefix prefix prefix
string(6) "prefix"
[0,2,3,"W"]
