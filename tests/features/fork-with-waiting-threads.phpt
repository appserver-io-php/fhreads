--TEST--
fork() while threads wait for a monitor or fight for it: it is usable in the child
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

class Waiter extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        $this->o->synchronized(function () {
            sync_inc($this->control, 'waiting');
            while (!isset($this->o['go'])) $this->o->wait();
        });
    }
}
class Contender extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        sync_inc($this->control, 'contending');
        for ($i = 0; $i < 200; $i++) {
            $this->o->synchronized(function () { $this->o['n'] = ($this->o['n'] ?? 0) + 1; });
        }
    }
}
function status($pid) { pcntl_waitpid($pid, $s); return pcntl_wifexited($s) ? pcntl_wexitstatus($s) : 'signal ' . pcntl_wtermsig($s); }

$o = new Threaded;
$control = new Threaded;
$threads = [];
for ($i = 0; $i < 3; $i++) ($threads[] = new Waiter($o, $control))->start();
sync_until($control, 'waiting', 3);

$bad = 0;
for ($round = 0; $round < 10; $round++) {
    /* We hold the monitor, so none of them does. Some sleep in its queue. */
    $pid = $o->synchronized(function () use ($o, $control, &$threads, $round) {
        for ($i = 0; $i < 4; $i++) ($threads[] = new Contender($o, $control))->start();
        sync_until($control, 'contending', 4 * ($round + 1));
        usleep($round * 200);
        return pcntl_fork();
    });
    if (!$pid) {
        /* PHP itself uses the signal on some platforms, and only takes a note */
        pcntl_signal(SIGALRM, SIG_DFL);
        pcntl_alarm(20);
        /* only threads of this process are left */
        $child = new Threaded;
        $o['n'] = 0;
        $new = [];
        for ($i = 0; $i < 4; $i++) ($new[] = new Contender($o, $child))->start();
        foreach ($new as $t) $t->join();
        $n = $o['n'];
        /* notifyOne() must not reach a thread that is gone */
        $w = new Waiter($o, $child);
        $w->start();
        sync_wait($child, 'waiting');
        $o->synchronized(function () use ($o) { $o['go'] = true; $o->notifyOne(); });
        $w->join();
        $timeout = $o->synchronized(fn() => $o->wait(1000));
        exit($n === 800 && $timeout === false && !$o->isWaiting() ? 7 : 1);
    }
    if (status($pid) !== 7) $bad++;
}
var_dump($bad);
$o->synchronized(function () use ($o) { $o['go'] = true; $o->notify(); });
foreach ($threads as $t) $t->join();
var_dump($o['n']);
?>
--EXPECT--
int(0)
int(8000)
