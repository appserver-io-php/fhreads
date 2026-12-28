--TEST--
kill() interrupts a blocking system call
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $ready;

    public function run() {
        sync_set($this, 'ready');
        sleep(60);
        echo "must not be printed\n";
    }
}
$start = time();
$t = new T;
$t->start();
sync_wait($t, 'ready');
var_dump($t->kill());
var_dump($t->join());
var_dump($t->isTerminated(), $t->isRunning(), time() - $start < 50);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(false)
bool(true)
