--TEST--
A worker that was not shut down does not block the end of the script
--FILE--
<?php
class Task extends Threaded {
    public $done = false;
    public function run() {
        $this->done = true;
    }
}
$worker = new Worker;
$worker->start();
$task = new Task;
$worker->stack($task);
while (!$task->done) usleep(100);
echo "end of script\n";
?>
--EXPECT--
end of script
