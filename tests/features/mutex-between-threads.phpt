--TEST--
Mutex: exclusion, trylock() and unlock() by a thread that is not the owner
--FILE--
<?php
class Foreign extends Thread {
    public $mutex;

    public function __construct($mutex) {
        $this->mutex = $mutex;
    }
    public function run() {
        var_dump(Mutex::trylock($this->mutex));
        try {
            Mutex::unlock($this->mutex);
        } catch (RuntimeException $e) {
            echo get_class($e), "\n";
        }
    }
}
class Counter extends Thread {
    public $mutex;
    public $shared;

    public function __construct($mutex, $shared) {
        $this->mutex = $mutex;
        $this->shared = $shared;
    }
    public function run() {
        for ($i = 0; $i < 2000; $i++) {
            Mutex::lock($this->mutex);
            $this->shared->n = $this->shared->n + 1;
            Mutex::unlock($this->mutex);
        }
    }
}
$mutex = Mutex::create(true);
$t = new Foreign($mutex);
$t->start();
$t->join();
Mutex::unlock($mutex);

$shared = new Threaded;
$shared->n = 0;
$threads = [];
for ($i = 0; $i < 8; $i++) {
    $threads[$i] = new Counter($mutex, $shared);
    $threads[$i]->start();
}
foreach ($threads as $thread) $thread->join();
var_dump($shared->n, Mutex::destroy($mutex));
?>
--EXPECT--
bool(false)
RuntimeException
int(16000)
bool(true)
