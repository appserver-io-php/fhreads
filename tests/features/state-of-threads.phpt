--TEST--
isStarted(), isRunning(), isWaiting(), isJoined(), isTerminated()
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $go = false;

    public function run() {
        $this->synchronized(function () {
            while (!$this->go) {
                $this->wait();
            }
        });
    }
}
function state(Thread $t) {
    foreach (['isStarted', 'isRunning', 'isJoined', 'isTerminated'] as $method) {
        echo $method, '=', (int) $t->$method(), ' ';
    }
    echo "\n";
}

$t = new T;
state($t);
var_dump($t->isWaiting(), $t->getTerminationInfo());
$t->start();
while (!$t->isWaiting()) {
    usleep(100);
}
state($t);
$t->synchronized(function () use ($t) {
    $t->go = true;
    $t->notify();
});
$t->join();
state($t);
var_dump($t->isWaiting(), $t->getTerminationInfo());
?>
--EXPECT--
isStarted=0 isRunning=0 isJoined=0 isTerminated=0 
bool(false)
bool(false)
isStarted=1 isRunning=1 isJoined=0 isTerminated=0 
isStarted=1 isRunning=0 isJoined=1 isTerminated=0 
bool(false)
bool(false)
