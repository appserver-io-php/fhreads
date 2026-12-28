--TEST--
Stress: closures travel between threads
--FILE--
<?php
class T extends Thread {
    public $slots;
    public $id;
    public $bad;
    public function __construct($slots, $id) {
        $this->slots = $slots;
        $this->id = $id;
    }
    public function run() {
        $bad = 0;
        for ($i = 0; $i < 1000; $i++) {
            $n = $this->id * 1000 + $i;
            $this->slots[$i % 8] = $i % 2
                ? function () use ($n) { static $x = 1; return [$n, $n * 2 + $x - 1]; }
                : fn() => [$n, array_sum(array_map(fn($v) => $v, [$n, $n]))];
            $closure = $this->slots[($i * 3) % 8] ?? null;
            if ($closure) {
                [$a, $b] = $closure();
                if ($b !== $a * 2) $bad++;
            }
        }
        $this->bad = $bad;
    }
}
$slots = new Threaded;
$threads = [];
for ($i = 0; $i < 12; $i++) {
    $threads[$i] = new T($slots, $i);
    $threads[$i]->start();
}
$bad = 0;
foreach ($threads as $thread) {
    $thread->join();
    $bad += $thread->bad;
}
foreach ($slots as $closure) {
    [$a, $b] = $closure();
    if ($b !== $a * 2) $bad++;
}
var_dump($bad, count($slots));
?>
--EXPECT--
int(0)
int(8)
