--TEST--
synchronized() does not starve: threads that take the monitor all the time let others in
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Greedy extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        sync_inc($this->control, 'running');
        while (!isset($this->control['stop'])) {
            $this->o->synchronized(function () { $this->o['n'] = $this->o['n'] + 1; });
        }
    }
}
class Modest extends Thread {
    public $slowest = 0;
    public function __construct(public $o, public $control) {}
    public function run() {
        sync_until($this->control, 'running', 3);
        $slowest = 0;
        for ($i = 0; $i < 50; $i++) {
            $start = hrtime(true);
            $this->o->synchronized(function () { $this->o['n'] = $this->o['n'] + 1; });
            $slowest = max($slowest, hrtime(true) - $start);
            usleep(500);
        }
        $this->slowest = $slowest;
    }
}
$o = new Threaded;
$o['n'] = 0;
$control = new Threaded;
$greedy = $modest = [];
for ($i = 0; $i < 3; $i++) ($greedy[] = new Greedy($o, $control))->start();
for ($i = 0; $i < 40; $i++) ($modest[] = new Modest($o, $control))->start();
foreach ($modest as $t) {
    $t->join();
    if ($t->slowest > 5e9) echo "waited ", $t->slowest / 1e9, " s\n";
}
$control['stop'] = true;
foreach ($greedy as $t) $t->join();
echo "done\n";
?>
--EXPECT--
done
