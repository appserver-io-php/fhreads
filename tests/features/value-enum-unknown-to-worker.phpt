--TEST--
Enum declared after the worker was started
--FILE--
<?php
$worker = new Worker;
$worker->start();

if (true) {
    enum Level: int {
        case Low = 1;
        case High = 2;
    }
    class Task extends Threaded {
        public $level;
        public $result;

        public function run() {
            $this->result = [$this->level === Level::High, Level::from(1)];
        }
    }
}

$task = new Task;
$task->level = Level::High;
$worker->stack($task);
$worker->shutdown();
var_dump($task->result);
?>
--EXPECT--
array(2) {
  [0]=>
  bool(true)
  [1]=>
  enum(Level::Low)
}
