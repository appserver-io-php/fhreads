--TEST--
synchronized() can be entered again by the same thread
--FILE--
<?php
$t = new Threaded;
$depth = function ($n) use ($t, &$depth) {
    return $n === 0 ? 0 : 1 + $t->synchronized($depth, $n - 1);
};
var_dump($depth(500));

/* completely released afterwards */
$thread = new class extends Thread {
    public $t;
    public function run() {
        $this->t->synchronized(function () { echo "entered\n"; });
    }
};
$thread->t = $t;
$thread->start();
$thread->join();
?>
--EXPECT--
int(500)
entered
