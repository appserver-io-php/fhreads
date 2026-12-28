--TEST--
kill() of threads that were notified but do not have the monitor yet
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        $this->o->synchronized(function () {
            sync_inc($this->control, 'waiting');
            $this->o->wait();
            usleep(1); /* a killed thread ends here at the latest */
        });
        if (isset($this->control['killed'])) echo "must not be printed\n";
    }
}
for ($round = 0; $round < 20; $round++) {
    $o = new Threaded;
    $control = new Threaded;
    $threads = [];
    for ($i = 0; $i < 5; $i++) ($threads[] = new T($o, $control))->start();
    sync_until($control, 'waiting', 5);
    $o->synchronized(function () use ($o, $control, $threads, $round) {
        if ($round % 2) usleep(1000);
        $o->notify();
        $control['killed'] = true;
        foreach ($threads as $t) $t->kill();
        /* nobody can have it now, and they must not count as waiting any more */
        if ($o->isWaiting()) echo "still waiting\n";
    });
    foreach ($threads as $t) $t->join();
    if (!$o->synchronized(fn() => true)) echo "not free\n";
}
echo "done\n";
?>
--EXPECT--
done
