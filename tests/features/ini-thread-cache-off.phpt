--TEST--
fhreads.thread_cache=0: every thread uses a new system thread
--INI--
fhreads.thread_cache=0
--FILE--
<?php
class T extends Thread {
    public $n;
    public function __construct($n) { $this->n = $n; }
    public function run() { $this->n = $this->n * 2; }
}
var_dump(ini_get('fhreads.thread_cache'));
$sum = 0;
for ($i = 0; $i < 50; $i++) {
    $t = new T($i);
    $t->start();
    $t->join();
    $sum += $t->n;
}
var_dump($sum);
?>
--EXPECT--
string(1) "0"
int(2450)
