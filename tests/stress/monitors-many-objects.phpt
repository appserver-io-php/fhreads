--TEST--
Stress: monitors of many short-lived objects
--FILE--
<?php
class Task extends Threaded {
    public $done = false;
    public function run() {
        $this->synchronized(function () {
            $this->done = true;
            $this->notify();
        });
    }
}
class Client extends Thread {
    public $n = 0;
    public function run() {
        $worker = new Worker;
        $worker->start();
        for ($i = 0; $i < 1000; $i++) {
            $task = new Task;
            $worker->stack($task);
            $task->synchronized(function () use ($task) {
                while (!$task->done) $task->wait();
            });
            $this->n++;
        }
        $worker->shutdown();
    }
}
$clients = [];
for ($i = 0; $i < 8; $i++) {
    $clients[$i] = new Client;
    $clients[$i]->start();
}
$n = 0;
foreach ($clients as $client) {
    $client->join();
    $n += $client->n;
}
var_dump($n);
?>
--EXPECT--
int(8000)
