--TEST--
kill() affects one thread only and leaves the thread cache usable
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Victim extends Thread {
    public $ready;
    public function run() {
        sync_set($this, 'ready');
        while (true) usleep(1000);
    }
}
class Survivor extends Thread {
    public $stop = false;
    public $rounds = 0;
    public function run() {
        while (!$this->stop) {
            $this->rounds++;
            usleep(100);
        }
    }
}
$survivor = new Survivor;
$survivor->start();
for ($i = 0; $i < 10; $i++) {
    $victim = new Victim;
    $victim->start();
    sync_wait($victim, 'ready');
    $victim->kill();
    $victim->join();
    /* a reused system thread must not be killed again */
    $next = new class extends Thread {
        public $ok;
        public function run() { usleep(1000); $this->ok = true; }
    };
    $next->start();
    $next->join();
    if (!$victim->isTerminated() || !$next->ok || $next->isTerminated()) {
        echo "failed in round $i\n";
    }
}
$survivor->stop = true;
$survivor->join();
var_dump($survivor->rounds > 0, $survivor->isTerminated());
?>
--EXPECT--
bool(true)
bool(false)
