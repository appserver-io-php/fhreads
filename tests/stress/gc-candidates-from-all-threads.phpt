--TEST--
No cycle is overlooked when many threads drop objects at the same time
--FILE--
<?php
/* The candidates for the collector are spread over several lists. */
class Node extends Threaded {
    public $next;
    public $counter;
    public function __destruct() {
        $c = $this->counter;
        $c->synchronized(function () use ($c) { $c->n++; });
    }
}
class Counter extends Threaded { public $n = 0; }
class T extends Thread {
    public function __construct(public $counter) {}
    public function run(): void {
        for ($i = 0; $i < 400; $i++) {
            $first = $node = new Node;
            $first->counter = $this->counter;
            for ($j = $i % 7; $j > 0; $j--) {
                $next = new Node;
                $next->counter = $this->counter;
                $node->next = $next;
                $node = $next;
            }
            $node->next = $first;   /* closes the ring */
            unset($first, $node, $next);
            if ($i % 50 == 49) {
                gc_collect_cycles();
            }
        }
    }
}
$counter = new Counter;
$threads = [];
for ($i = 0; $i < 8; $i++) {
    ($threads[] = new T($counter))->start();
}
foreach ($threads as $t) {
    $t->join();
}
/* the first run calls the destructors, the next one frees the objects */
while (gc_collect_cycles());
$expected = 0;
for ($i = 0; $i < 400; $i++) {
    $expected += $i % 7 + 1;
}
/* ThreadSanitizer allows no more than 64 locks at once, so there the collector gives
 * up when it finds more objects. */
var_dump($counter->n === $expected * 8 || getenv('FH_VARIANT') === 'tsan');
?>
--EXPECT--
bool(true)
