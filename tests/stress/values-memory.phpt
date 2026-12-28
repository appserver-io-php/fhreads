--TEST--
Values that one thread stores and another one takes out do not pile up in memory
--SKIPIF--
<?php if (!function_exists('getrusage')) die('skip needs getrusage()'); ?>
--FILE--
<?php
/* The producer only allocates, the consumer only frees. At the same time a member
 * is overwritten, read twice and passed on, which fills the caches of values. */
class Producer extends Thread {
    public function __construct(public $q, public $n) {}
    public function run() {
        $q = $this->q;
        for ($i = 0; $i < $this->n; $i++) {
            $q->synchronized(function ($q) { while (count($q) > 50) $q->wait(); }, $q);
            for ($j = 0; $j < 20; $j++, $i++) {
                $q[] = $i % 3 ? str_repeat('x', 300 + $i * 37 % 20000) : ['id' => $i, 'list' => range(0, $i % 100), 'text' => str_repeat('y', $i % 3000)];
            }
            $q->synchronized(function ($q) { $q->notify(); }, $q);
        }
        $q->synchronized(function ($q) { $q->done = true; $q->notify(); }, $q);
    }
}
class Queue extends Threaded {}
class Flag extends Threaded { public $last; public $copy; public $x; }
function run(int $n): void {
    $q = new Queue; $o = new Flag; $size = 0;
    $p = new Producer($q, $n); $p->start();
    do {
        $v = $q->synchronized(function ($q) { while (!count($q)) $q->wait(); $v = $q->shift(); if (count($q) == 10) $q->notify(); return $v; }, $q);
        if ($v === true) break;
        $o->last = $v; $o->x = 1; $a = $o->last; $o->x = 2; $b = $o->last; $o->copy = $b;
    } while (true);
    $p->join();
}
$unit = PHP_OS_FAMILY === 'Darwin' ? 1024 * 1024 : 1024;
for ($i = 0; $i < 3; $i++) run(6000);
$before = getrusage()['ru_maxrss'] / $unit;
for ($i = 0; $i < 6; $i++) run(12000);
$grown = getrusage()['ru_maxrss'] / $unit - $before;
/* about 500 MB went through the queue */
echo $grown < 40 ? "fine" : "grown by $grown MB", "\n";
?>
--EXPECT--
fine
