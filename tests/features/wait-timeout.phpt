--TEST--
wait() with a timeout
--FILE--
<?php
$t = new Threaded;
foreach ([1, 1000, 200000, 1100000] as $timeout) {
    $start = hrtime(true);
    $result = $t->synchronized(fn() => $t->wait($timeout));
    $elapsed = (hrtime(true) - $start) / 1000;
    var_dump($result);
    if ($elapsed < $timeout * 0.95 || $elapsed > $timeout + 5000000) {
        echo "waited $elapsed instead of $timeout\n";
    }
}
/* a lost notification does not wake up a later wait */
$t->notify();
var_dump($t->synchronized(fn() => $t->wait(1000)));
?>
--EXPECT--
bool(false)
bool(false)
bool(false)
bool(false)
bool(false)
