--TEST--
wait() and notify() without synchronized()
--FILE--
<?php
class T extends Thread {
    public $done = false;

    public function run() {
        while (!$this->done) {
            $this->notify();
            usleep(100);
        }
    }
}
$t = new T;
$t->start();
var_dump($t->wait());
$t->done = true;
$t->join();
var_dump($t->wait(1000));
?>
--EXPECT--
bool(true)
bool(false)
