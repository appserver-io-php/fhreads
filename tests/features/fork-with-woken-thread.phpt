--TEST--
fork() while a thread was woken for a monitor but does not have it yet: the child must not rely on it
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
require __DIR__ . '/../helpers.inc';

class Contender extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        $nothing = function () {};
        sync_inc($this->control, 'contending');
        $this->o->synchronized($nothing);
    }
}
$bad = [];
for ($round = 0; $round < 30; $round++) {
    $o = new Threaded;
    $control = new Threaded;
    $threads = [];
    $fork = function () { return pcntl_fork(); };
    $o->synchronized(function () use ($o, $control, &$threads) {
        for ($i = 0; $i < 2; $i++) ($threads[] = new Contender($o, $control))->start();
        sync_until($control, 'contending', 2);
        /* until they sleep, but less than the millisecond after which they get it */
        usleep(100);
    });
    /* One of them was woken just now, but we are faster. */
    $pid = $o->synchronized($fork);
    if (!$pid) {
        /* PHP itself uses the signal on some platforms, and only takes a note */
        pcntl_signal(SIGALRM, SIG_DFL);
        pcntl_alarm(5);
        $child = new Threaded;
        $t = new Contender($o, $child);
        $o->synchronized(function () use ($t, $child) {
            $t->start();
            sync_until($child, 'contending', 1);
            usleep(2000);
        });
        /* It sleeps, and the monitor was released only once. */
        $t->join();
        exit(7);
    }
    pcntl_waitpid($pid, $status);
    if (!pcntl_wifexited($status) || pcntl_wexitstatus($status) !== 7) {
        $bad[] = $round;
        if (count($bad) > 1) break;
    }
    foreach ($threads as $t) $t->join();
}
echo $bad ? "child failed\n" : "done\n";
?>
--EXPECT--
done
