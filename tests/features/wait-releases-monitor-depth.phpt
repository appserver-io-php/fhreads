--TEST--
wait() inside nested synchronized() releases the monitor completely
--FILE--
<?php
class T extends Thread {
    public $ping = false;

    public function run() {
        $this->synchronized(function () {
            $this->ping = true;
            $this->notify();
        });
    }
}
$t = new T;
$t->synchronized(function () use ($t) {
    $t->synchronized(function () use ($t) {
        $t->start();
        while (!$t->ping) {
            $t->wait();
        }
        echo "inner\n";
    });
    /* still inside the outer block */
    echo "outer\n";
});
$t->join();
?>
--EXPECT--
inner
outer
