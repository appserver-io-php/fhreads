--TEST--
wait() with a timeout is accurate while other threads use the monitor and notify somebody else
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Busy extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        while (!isset($this->control['stop'])) {
            $this->o->synchronized(function () { $this->o['n'] = $this->o['n'] + 1; });
        }
    }
}
$o = new Threaded;
$o['n'] = 0;
$control = new Threaded;
$threads = [];
for ($i = 0; $i < 4; $i++) {
    $threads[$i] = new Busy($o, $control);
    $threads[$i]->start();
}
$early = $late = $signaled = 0;
for ($i = 0; $i < 100; $i++) {
    $timeout = 100 + $i * 50;
    $start = hrtime(true);
    $signaled += $o->synchronized(fn() => $o->wait($timeout));
    $elapsed = (hrtime(true) - $start) / 1000;
    $early += $elapsed < $timeout - 1;
    /* generous for one of them, a thread may lose its core */
    $late += $elapsed > $timeout + 100000;
}
$control['stop'] = true;
foreach ($threads as $t) $t->join();
var_dump($early, $late < 10, $signaled, $o->isWaiting());

/* The monitor is taken when the time is over: wait() still needs it to return. */
class Holder extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        $this->o->synchronized(function () {
            sync_set($this->control, 'holds');
            usleep(100000);
            $this->o['released'] = true;
        });
    }
}
$h = new Holder($o, $control);
$o->synchronized(function () use ($o, $h, $control) {
    $h->start();
    var_dump($o->wait(20000));
    if (isset($control['holds'])) {
        var_dump(isset($o['released']));
    } else { /* the thread started too late */
        var_dump(true);
    }
});
$h->join();
?>
--EXPECT--
int(0)
bool(true)
int(0)
bool(false)
bool(false)
bool(true)
