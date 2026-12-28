--TEST--
Stress: threads are killed at any moment of their life
--FILE--
<?php
class Victim extends Thread {
    public $kind;
    public $shared;
    public function __construct($kind, $shared) {
        $this->kind = $kind;
        $this->shared = $shared;
    }
    public function run() {
        while (true) {
            switch ($this->kind) {
                case 0: for ($i = 0; $i < 1000; $i++); break;
                case 1: usleep(1000); break;
                case 2: $this->shared->synchronized(fn() => $this->shared->wait()); break;
                case 3: $this->shared["k" . mt_rand(0, 50)] = [str_repeat('x', 100), new Threaded]; break;
                case 4: $this->shared->synchronized(function () { $this->shared->n = ($this->shared['n'] ?? 0) + 1; }); break;
                case 5: $list = range(1, 1000); sort($list); break;
                case 6: foreach ($this->shared as $k => $v) unset($this->shared[$k]); break;
                case 7: $c = new class extends Threaded { public $x = [1]; }; $c->y = $this; break;
            }
        }
    }
}
$shared = new Threaded;
$bad = 0;
for ($round = 0; $round < 60; $round++) {
    $threads = [];
    for ($i = 0; $i < 16; $i++) {
        $threads[$i] = new Victim($i % 8, $shared);
        $threads[$i]->start();
    }
    if ($round % 3) {
        usleep(100 * ($round % 20));
    }
    foreach ($threads as $thread) $thread->kill();
    foreach ($threads as $thread) {
        $thread->join();
        if (!$thread->isTerminated()) $bad++;
    }
}
var_dump($bad);

/* everything is still usable */
$shared->synchronized(function () use ($shared) { $shared->n = 'n'; });
var_dump($shared->lock(), $shared->n, $shared->unlock());
$t = new class extends Thread {
    public $ok;
    public function run() { $this->ok = true; }
};
$t->start();
$t->join();
var_dump($t->ok, $t->isTerminated());
?>
--EXPECT--
int(0)
bool(true)
string(1) "n"
bool(true)
bool(true)
bool(false)
