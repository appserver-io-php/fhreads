--TEST--
fork() while threads are running: start a thread in the child, end the child, end a child of a thread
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
/* no JIT: a thread that is compiling holds a lock of OPcache, which stays locked in
 * the child */
class Busy extends Thread {
    public $stop = false;
    public function run() { $a = []; while (!$this->stop) { $a[] = str_repeat('x', count($a) * 10); if (count($a) > 200) $a = []; } }
}
class Later extends Thread {
    public $value;
    public function run() { usleep(20000); $this->value = 'result'; }
}
class Forker extends Thread {
    public $pid;
    public function run() { $pid = pcntl_fork(); if ($pid) $this->pid = $pid; else echo "child of the thread\n"; }
}
function status($pid) { pcntl_waitpid($pid, $s); return pcntl_wifexited($s) ? pcntl_wexitstatus($s) : 'signal ' . pcntl_wtermsig($s); }

$busy = [new Busy, new Busy];
$later = new Later;
foreach ($busy as $t) $t->start();
if (!($pid = pcntl_fork())) {
    /* the busy threads do not exist here */
    var_dump($busy[0]->join());
    $later->start();
    var_dump($later->join(), $later->value);
    exit(3);
}
var_dump(status($pid));
for ($i = $bad = 0; $i < 10; $i++) {
    if (!($pid = pcntl_fork())) exit(0);
    if (status($pid) !== 0) $bad++;
}
var_dump($bad);
foreach ($busy as $t) $t->stop = true;
foreach ($busy as $t) $t->join();

$f = new Forker;
$f->start();
$f->join();
var_dump(status($f->pid), $later->isStarted());
?>
--EXPECT--
bool(true)
bool(true)
string(6) "result"
int(3)
int(0)
child of the thread
int(0)
bool(false)
