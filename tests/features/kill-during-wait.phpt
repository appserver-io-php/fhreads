--TEST--
kill() wakes up a thread in wait() and releases its monitors
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $control;
    public $never;

    public function __construct($control, $never) {
        $this->control = $control;
        $this->never = $never;
    }

    public function run() {
        $this->never->synchronized(function () {
            sync_set($this->control, 'waiting');
            $this->never->wait();
            echo "must not be printed\n";
        });
        echo "must not be printed\n";
    }
}
$control = new Threaded;
$never = new Threaded;
$t = new T($control, $never);
$t->start();
sync_wait($control, 'waiting');
$t->kill();
$t->join();
var_dump($t->isTerminated(), $never->isWaiting());
$never->synchronized(function () { echo "free\n"; });
?>
--EXPECT--
bool(true)
bool(false)
free
