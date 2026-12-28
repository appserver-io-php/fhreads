--TEST--
collect() sees every task that was only created for stack(), no matter how fast the worker is
--FILE--
<?php
class Task extends Threaded {
    public function run() {}
}
/* More threads than cores: some get interrupted right after stack(). */
class Creator extends Thread {
    public $missing = 0;
    public function run() {
        $missing = 0;
        $rounds = in_array(getenv('FH_VARIANT'), ['asan', 'tsan']) ? 40 : 400;
        for ($i = 0; $i < $rounds; $i++) {
            $w = new Worker;
            $w->start();
            for ($k = 0; $k < 10; $k++) $w->stack(new Task);
            $calls = 0;
            while ($w->collect(function ($task) use (&$calls) { $calls++; return true; })) usleep(50);
            $missing += 10 - $calls;
            $w->shutdown();
        }
        $this->missing = $missing;
    }
}
$creators = [];
for ($i = 0; $i < 32; $i++) {
    $creators[$i] = new Creator;
    $creators[$i]->start();
}
$missing = 0;
foreach ($creators as $creator) {
    $creator->join();
    $missing += $creator->missing;
}
var_dump($missing);
?>
--EXPECT--
int(0)
