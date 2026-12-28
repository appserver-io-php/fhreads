--TEST--
Fhreads\Queue: shared objects stay shared, values that cannot be stored leave the queue intact, cycles are collected
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Item extends Threaded {
    public $n = 0;
    public $queue;
    public function __destruct() { echo 'destroyed ', $this->n, "\n"; }
}
class T extends Thread {
    public function __construct(public $in, public $out) {}
    public function run() {
        while ($o = $this->in->take()) { $o->n++; $this->out->put($o); }
    }
}
$in = new Fhreads\Queue;
$out = new Fhreads\Queue;
$t = new T($in, $out);
$t->start();
$o = new Item;
$in->put($o);
$p = $out->take();
var_dump($p === $o, $o->n);
$in->close();
$t->join();
unset($p, $o, $t);

/* neither the element nor the queue suffer */
$q = new Fhreads\Queue(2);
$q->put('a');
$deep = [];
for ($i = 0; $i < 3; $i++) $deep = [$deep, (function () { yield 1; })()];
echo thrown(fn() => $q->put($deep)), "\n";
var_dump($q->put('b', 0), $q->put('c', 0), count($q), $q->take(), $q->take());

/* the queue holds itself, once in each part */
$q = new Fhreads\Queue;
$q->put($q);
$q->put('x');
var_dump(count($q));
$q->put($q);
unset($q);
var_dump(gc_collect_cycles());

$q = new Fhreads\Queue;
$o = new Item;
$o->n = 10;
$o->queue = $q;
$q->put($o);
unset($o);
gc_collect_cycles();
var_dump(count($q), $q[0]->n);
unset($q);
echo "collect\n";
gc_collect_cycles();

/* elements die with their queue */
$q = new Fhreads\Queue;
$o = new Item;
$o->n = 20;
$q->put($o);
unset($o);
unset($q);
echo "end\n";
?>
--EXPECT--
bool(true)
int(1)
destroyed 1
RuntimeException
bool(true)
bool(false)
int(2)
string(1) "a"
string(1) "b"
int(2)
int(1)
int(1)
int(10)
collect
destroyed 10
destroyed 20
end
