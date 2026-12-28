--TEST--
fork() while other threads are being created: the child can start threads
--EXTENSIONS--
pcntl
posix
--INI--
opcache.protect_memory=0
opcache.jit=disable
--SKIPIF--
<?php
if (in_array(getenv("FH_VARIANT"), ["asan", "tsan"])) die("skip sanitizers do not support threads after fork()");
?>
--FILE--
<?php
/* No JIT and no protect_memory (for debugging): both make threads take a lock of OPcache
 * all the time, which stays locked in the child. */
class U extends Thread {
    public $r;
    public function run() { $this->r = 1; }
}
class Starter extends Thread {
    public function run() {
        $t = new U;
        $t->start();
        $t->join();
    }
}
$bad = 0;
$end = microtime(true) + 10;
while (!$bad && microtime(true) < $end) {
    $others = [];
    for ($i = 0; $i < 3; $i++) {
        $others[$i] = new Starter;
        $others[$i]->start();
    }
    $pid = pcntl_fork();
    if (!$pid) {
        $t = new U;
        $t->start();
        $t->join();
        exit($t->r === 1 ? 0 : 7);
    }
    $limit = microtime(true) + 5;
    while (($p = pcntl_waitpid($pid, $status, WNOHANG)) == 0 && microtime(true) < $limit) usleep(100);
    if ($p == 0) {
        posix_kill($pid, SIGKILL);
        pcntl_waitpid($pid, $status);
        echo "the child hangs\n";
        $bad++;
    } elseif ($status != 0) {
        echo "the child ended with $status\n";
        $bad++;
    }
    foreach ($others as $t) $t->join();
}
echo "done\n";
?>
--EXPECT--
done
