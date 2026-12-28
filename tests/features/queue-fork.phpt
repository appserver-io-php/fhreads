--TEST--
fork() while threads wait for a Fhreads\Queue: it is usable in the child
--EXTENSIONS--
pcntl
--INI--
opcache.jit=disable
--SKIPIF--
<?php
if (in_array(getenv("FH_VARIANT"), ["asan", "tsan"])) die("skip sanitizers do not support threads after fork()");
?>
--FILE--
<?php
class Consumer extends Thread {
    public $sum = 0;
    public function __construct(public $queue) {}
    public function run() { for ($sum = 0; ($x = $this->queue->take()) !== null; ) $sum += $x; $this->sum = $sum; }
}
class Producer extends Thread {
    public function __construct(public $queue, public $n) {}
    public function run() { for ($i = 0; $i < $this->n; $i++) $this->queue->put(1); }
}
$empty = new Fhreads\Queue;
$full = new Fhreads\Queue(1);
$full->put(1);
$threads = [];
for ($i = 0; $i < 3; $i++) {
    ($threads[] = new Consumer($empty))->start();
    ($threads[] = new Producer($full, 1))->start();
}
usleep(50000); /* all of them sleep now */
$pid = pcntl_fork();
if (!$pid) {
    pcntl_signal(SIGALRM, SIG_DFL);
    pcntl_alarm(20);
    $ok = $full->take() === 1 && $full->take(1000) === null && count($full) === 0;
    $c = new Consumer($empty);
    $c->start();
    usleep(10000);
    $empty->put(5);
    $empty->put(6);
    $empty->close();
    $c->join();
    $p = new Producer($full, 3);
    $p->start();
    for ($n = 0; $n < 3; ) $n += $full->take();
    $p->join();
    exit($ok && $c->sum === 11 ? 7 : 1);
}
pcntl_waitpid($pid, $status);
var_dump(pcntl_wifexited($status) ? pcntl_wexitstatus($status) : 'signal ' . pcntl_wtermsig($status));
for ($i = 0; $i < 4; $i++) $full->take();
for ($i = 0; $i < 3; $i++) $empty->put(1);
$empty->close();
$sum = 0;
foreach ($threads as $t) { $t->join(); $sum += $t->sum ?? 0; }
var_dump($sum, count($full));
?>
--EXPECT--
int(7)
int(3)
int(0)
