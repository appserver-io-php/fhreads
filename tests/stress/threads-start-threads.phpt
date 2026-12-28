--TEST--
Stress: 16 threads start and join threads at the same time
--FILE--
<?php
class Child extends Thread {
    public $n;
    public function __construct($n) { $this->n = $n; }
    public function run() { $this->n = $this->n + 1; }
}
class ParentThread extends Thread {
    public $sum;
    public function run() {
        $sum = 0;
        for ($i = 0; $i < 50; $i++) {
            $a = new Child($i);
            $b = new Child($i);
            $a->start();
            $b->start(PTHREADS_INHERIT_NONE);
            $a->join();
            $b->join();
            $sum += $a->n + $b->n;
        }
        $this->sum = $sum;
    }
}
$threads = [];
for ($i = 0; $i < 16; $i++) {
    $threads[$i] = new ParentThread;
    $threads[$i]->start();
}
$sums = [];
foreach ($threads as $thread) {
    $thread->join();
    $sums[] = $thread->sum;
}
var_dump(count($sums), array_unique($sums));
?>
--EXPECT--
int(16)
array(1) {
  [0]=>
  int(2550)
}
