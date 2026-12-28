--TEST--
Stress: 16 threads increment one counter inside synchronized()
--FILE--
<?php
class T extends Thread {
    public $counter;
    public function __construct($counter) { $this->counter = $counter; }
    public function run() {
        $counter = $this->counter;
        $increment = function () use ($counter) {
            $counter->n++;
            $counter['offset'] += 2;
        };
        for ($i = 0; $i < 10000; $i++) {
            $counter->synchronized($increment);
        }
    }
}
$counter = new Threaded;
$counter->n = 0;
$counter['offset'] = 0;
$threads = [];
for ($i = 0; $i < 16; $i++) {
    $threads[$i] = new T($counter);
    $threads[$i]->start();
}
foreach ($threads as $thread) $thread->join();
var_dump($counter->n, $counter['offset']);
?>
--EXPECT--
int(160000)
int(320000)
