--TEST--
kill() that arrives inside a finally block stops the thread
--EXTENSIONS--
posix
--FILE--
<?php
class T extends Thread {
    public $ready;

    public function run() {
        /* One instruction in the finally block takes nearly all of the time, so the
         * next one that looks for an interrupt is the return from the block. */
        $a = range(1, 300000);
        $b = $a;
        $b[] = 1;
        array_pop($b);
        $this->ready = 1;
        while (true) {
            try {
                $y = 1;
            } finally {
                $x = ($a == $b);
            }
        }
    }
}

for ($i = 0; $i < 5; $i++) {
    $t = new T;
    $t->start();
    while (!$t->ready) usleep(100);
    usleep(1000 * $i);
    $end = microtime(true) + 5;
    do {
        $t->kill();
        usleep(1000);
    } while ($t->isRunning() && microtime(true) < $end);
    if ($t->isRunning()) {
        echo "still running\n";
        posix_kill(getmypid(), 9); /* join() would wait forever */
    }
    $t->join();
}
echo "done\n";
?>
--EXPECT--
done
