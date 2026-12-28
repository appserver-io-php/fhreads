--TEST--
Tasks of one worker share its context
--FILE--
<?php
class Registry {
    public static $connection;
}
class Task extends Threaded {
    public $result;
    public function run() {
        static $calls = 0;
        $calls++;
        Registry::$connection ??= new ArrayObject;
        Registry::$connection[] = $calls;
        $this->result = count(Registry::$connection) . "/$calls";
    }
}
$w = new Worker;
$w->start();
$tasks = [];
for ($i = 0; $i < 3; $i++) {
    $w->stack($tasks[$i] = new Task);
}
$w->shutdown();
foreach ($tasks as $task) {
    echo $task->result, "\n";
}
var_dump(Registry::$connection);
?>
--EXPECT--
1/1
2/2
3/3
NULL
