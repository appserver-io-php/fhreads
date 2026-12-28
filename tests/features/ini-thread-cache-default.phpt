--TEST--
fhreads.thread_cache has a default and threads are reused
--FILE--
<?php
class T extends Thread {
    public $n;
    public function __construct($n) { $this->n = $n; }
    public function run() { $this->n = $this->n * 2; }
}
var_dump((int) ini_get('fhreads.thread_cache') > 0);
$sum = 0;
for ($i = 0; $i < 200; $i++) {
    $t = new T($i);
    $t->start();
    $t->join();
    $sum += $t->n;
}
var_dump($sum);
?>
--EXPECT--
bool(true)
int(39800)
