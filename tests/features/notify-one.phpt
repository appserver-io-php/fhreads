--TEST--
notifyOne() wakes exactly one waiter, notify() all of them
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Waiter extends Thread {
    public $gate;
    public $control;

    public function __construct($gate, $control) {
        $this->gate = $gate;
        $this->control = $control;
    }

    public function run() {
        $this->gate->synchronized(function () {
            /* the gate is only free again when we are waiting */
            sync_inc($this->control, 'waiting');
            $this->gate->wait();
        });
        sync_inc($this->control, 'woken');
    }
}

$gate = new Threaded;
$control = new Threaded;
$threads = [];
for ($i = 0; $i < 5; $i++) {
    $threads[$i] = new Waiter($gate, $control);
    $threads[$i]->start();
}
sync_until($control, 'waiting', 5);

var_dump($gate->synchronized(fn() => $gate->notifyOne()));
sync_until($control, 'woken', 1);
/* nobody else shows up */
var_dump($control->synchronized(function () use ($control) {
    return $control->wait(200000) || $control['woken'] !== 1;
}));

$gate->synchronized(fn() => $gate->notifyOne());
sync_until($control, 'woken', 2);
$gate->synchronized(fn() => $gate->notify());
foreach ($threads as $thread) {
    $thread->join();
}
var_dump($control['woken']);
?>
--EXPECT--
bool(true)
bool(false)
int(5)
