--TEST--
Last references are dropped while the collector looks at the candidates
--FILE--
<?php
class Item extends Threaded { public $s; }
class T extends Thread {
    public $stop = false;
    public function run() {
        $q = new Threaded;
        $w = new Worker; /* its queue is scanned, too */
        while (!$this->stop) {
            for ($k = 0; $k < 500; $k++) {
                $i = new Item;
                $i->s = [1];
                $q->x = $i;
                $w->stack($i);
                unset($i);
                $q->x = null;
                $w->unstack();
            }
        }
    }
}
$threads = [new T, new T, new T];
foreach ($threads as $t) $t->start();
$end = microtime(true) + 3;
while (microtime(true) < $end) gc_collect_cycles();
foreach ($threads as $t) $t->stop = true;
foreach ($threads as $t) $t->join();
echo "ok\n";
?>
--EXPECT--
ok
