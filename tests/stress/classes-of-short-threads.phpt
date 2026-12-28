--TEST--
Threads that read objects of classes declared by short threads do not keep all of these classes
--SKIPIF--
<?php
if (PHP_OS_FAMILY === 'Windows' || !(int) @shell_exec('ps -o rss= -p ' . getmypid())) die('skip needs ps');
if (in_array(getenv('FH_VARIANT'), ['asan', 'tsan'])) die('skip measures memory');
?>
--FILE--
<?php
$file = __DIR__ . '/classes-of-short-threads.inc';
$code = "<?php class Big {\n    public \$value;\n";
for ($i = 0; $i < 300; $i++) $code .= "    function f$i(\$x) { return \$x * $i + strlen('text $i' . \$x); }\n";
file_put_contents($file, $code . '}');

class Writer extends Thread {
    public function __construct(public $store, public $file) {}
    public function run() {
        require $this->file;
        $o = new Big;
        $o->value = 5;
        $this->store['o'] = $o;
    }
}
class Reader extends Thread {
    public function __construct(public $jobs, public $done) {}
    public function run() {
        while ($store = $this->jobs->take()) {
            $this->done->put($store['o']->f2($store['o']->value));
        }
    }
}
$rss = fn () => (int) shell_exec('ps -o rss= -p ' . getmypid());
$jobs = new Fhreads\Queue;
$done = new Fhreads\Queue;
$readers = [new Reader($jobs, $done), new Reader($jobs, $done)];
foreach ($readers as $r) $r->start();
$sum = 0;
$round = function ($n) use ($jobs, $done, $file, &$sum) {
    for ($i = 0; $i < $n; $i++) {
        $store = new Threaded;
        $w = new Writer($store, $file);
        $w->start(PTHREADS_INHERIT_NONE);
        $w->join();
        /* both readers and this thread see the class */
        $jobs->put($store);
        $jobs->put($store);
        $sum += $done->take() + $done->take();
    }
};
$round(100);
$before = $rss();
$round(300);
$grown = $rss() - $before;
echo $sum === 400 * 2 * 17 ? "sum ok\n" : "sum $sum\n";
echo $grown < 40000 ? "memory ok\n" : "grown by $grown KB\n";
$jobs->put(false);
$jobs->put(false);
foreach ($readers as $r) $r->join();
?>
--CLEAN--
<?php @unlink(__DIR__ . '/classes-of-short-threads.inc'); ?>
--EXPECT--
sum ok
memory ok
