--TEST--
Cond: signal, broadcast, timeout and invalid handles
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Waiter extends Thread {
    public $mutex;
    public $cond;
    public $shared;

    public function __construct($mutex, $cond, $shared) {
        $this->mutex = $mutex;
        $this->cond = $cond;
        $this->shared = $shared;
    }
    public function run() {
        Mutex::lock($this->mutex);
        sync_inc($this->shared, 'waiting');
        while ($this->shared->tickets === 0) {
            Cond::wait($this->cond, $this->mutex);
        }
        $this->shared->tickets = $this->shared->tickets - 1;
        Mutex::unlock($this->mutex);
        sync_inc($this->shared, 'done');
    }
}
$mutex = Mutex::create();
$cond = Cond::create();
$shared = new Threaded;
$shared->tickets = 0;
$threads = [];
for ($i = 0; $i < 4; $i++) {
    $threads[$i] = new Waiter($mutex, $cond, $shared);
    $threads[$i]->start();
}
sync_until($shared, 'waiting', 4);

Mutex::lock($mutex);
$shared->tickets = 1;
var_dump(Cond::signal($cond));
Mutex::unlock($mutex);
sync_until($shared, 'done', 1);

Mutex::lock($mutex);
$shared->tickets = 3;
var_dump(Cond::broadcast($cond));
Mutex::unlock($mutex);
foreach ($threads as $thread) $thread->join();
var_dump($shared['done'], $shared->tickets);

Mutex::lock($mutex);
$start = hrtime(true);
echo 'timeout: ', thrown(fn() => Cond::wait($cond, $mutex, 100000)), "\n";
var_dump(hrtime(true) - $start >= 95000000);
Mutex::unlock($mutex);

echo 'invalid: ', thrown(fn() => Cond::wait($cond, 12345, 1)), ' ', thrown(fn() => Cond::wait(12345, $mutex, 1)), ' ',
    thrown(fn() => Cond::signal($mutex)), ' ', thrown(fn() => Cond::broadcast(0)), "\n";
var_dump(Cond::destroy($cond));
echo 'destroyed: ', thrown(fn() => Cond::signal($cond)), ' ', thrown(fn() => Cond::destroy($cond)), "\n";
Mutex::destroy($mutex);
?>
--EXPECT--
bool(true)
bool(true)
int(4)
int(0)
timeout: RuntimeException
bool(true)
invalid: RuntimeException RuntimeException RuntimeException RuntimeException
bool(true)
destroyed: RuntimeException RuntimeException
