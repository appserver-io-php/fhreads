--TEST--
The cycle collector never empties an object that is just moving from a slot to a variable
--FILE--
<?php
class Item extends Threaded { public $payload; public $sub; }
class Consumer extends Thread {
    public $q, $lost = 0, $seen = 0, $stop = false;
    public function __construct($q) { $this->q = $q; }
    public function run() {
        $q = $this->q;
        $lost = $seen = 0;
        $keep = [];
        while (!$this->stop || count($q)) {
            if (!($i = $q->shift())) continue;
            $keep[] = $i;
            if (count($keep) >= 200) {
                foreach ($keep as $k) { $seen++; if ($k->payload !== 7) $lost++; }
                $keep = [];
            }
        }
        $this->lost = $lost;
        $this->seen = $seen;
    }
}
$q = new Threaded;
$h = new Threaded;
$h->q = $q;
$consumers = [new Consumer($q), new Consumer($q)];
foreach ($consumers as $c) $c->start();
unset($q);
$end = microtime(true) + 3;
$n = 0;
while (microtime(true) < $end) {
    $h->x = $n++;
    $q = $h->q;
    for ($k = 0; $k < 500; $k++) { $i = new Item; $i->payload = 7; $i->sub = [1]; $q[] = $i; }
    unset($i, $q);
    gc_collect_cycles();
}
$lost = $seen = 0;
foreach ($consumers as $c) $c->stop = true;
foreach ($consumers as $c) { $c->join(); $lost += $c->lost; $seen += $c->seen; }
var_dump($lost, $seen > 0);
?>
--EXPECT--
int(0)
bool(true)
