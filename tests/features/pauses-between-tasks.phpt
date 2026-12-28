--TEST--
Threads wake up reliably, whether they are still looking for work or already asleep
--FILE--
<?php
/* A waiting thread looks for about 20 us before it sleeps. Pauses around that length
 * hit the moment in between. A lost wake-up lets the test hang. */
class Task extends Threaded {
    public function __construct(public $log, public $n) {}
    public function run(): void { $this->log[] = $this->n; }
}
class W extends Worker { public function run(): void {} }
class T extends Thread {
    public function __construct(public $pause) {}
    public function run(): void { usleep($this->pause); }
}

$log = new Threaded;
$w = new W;
$w->start();
$expected = [];
for ($i = 0; $i < 3000; $i++) {
    $w->stack(new Task($log, $i));
    $expected[] = $i;
    if ($i % 100 == 99) {
        while (count($log) <= $i);     /* the worker is idle now */
        usleep($i % 1000 == 999 ? 2000 : 0);
    } else {
        $end = hrtime(true) + $i % 60 * 1000;
        while (hrtime(true) < $end);
    }
}
$w->shutdown();
var_dump((array) $log === $expected);

/* start() and join() after pauses of the same kind */
for ($i = 0; $i < 600; $i++) {
    $t = new T($i % 3 * 10);
    $t->start();
    $end = hrtime(true) + $i % 60 * 1000;
    while (hrtime(true) < $end);
    $t->join();
}

/* shutdown and kill of a worker that has just become idle, or is asleep */
foreach (['shutdown', 'kill'] as $how) {
    for ($i = 0; $i < 300; $i++) {
        $w = new W;
        $w->start();
        $end = hrtime(true) + $i % 60 * 1000;
        while (hrtime(true) < $end);
        if ($how == 'kill') {
            $w->kill();
        }
        $w->shutdown();
    }
    var_dump($w->isShutdown());
}
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
