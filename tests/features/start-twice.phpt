--TEST--
A thread can be started only once
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $go;
    public function run() {
        sync_wait($this, 'go');
        echo "run\n";
    }
}
$t = new T;
var_dump($t->start());
echo thrown(fn() => $t->start()), "\n";
sync_set($t, 'go');
$t->join();
echo thrown(fn() => $t->start()), "\n";
?>
--EXPECT--
bool(true)
RuntimeException
run
RuntimeException
