--TEST--
lock() makes a read-modify-write atomic
--FILE--
<?php
class T extends Thread {
    public $counter;

    public function __construct($counter) {
        $this->counter = $counter;
    }
    public function run() {
        for ($i = 0; $i < 2000; $i++) {
            $this->counter->lock();
            $this->counter->n = $this->counter->n + 1;
            $this->counter->unlock();
        }
    }
}
$counter = new Threaded;
$counter->n = 0;
$threads = [];
for ($i = 0; $i < 8; $i++) {
    $threads[$i] = new T($counter);
    $threads[$i]->start();
}
foreach ($threads as $thread) $thread->join();
var_dump($counter->n);
?>
--EXPECT--
int(16000)
