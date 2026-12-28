--TEST--
Fhreads\Queue and Fhreads\Atomic: everything inherited that would change the store is refused, reading works
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

$q = new Fhreads\Queue;
$q->put(1);
$q->put(['a' => 1]);
$a = new Fhreads\Atomic(5);
foreach ([$q, $a] as $o) {
    foreach ([
        function () use ($o) { $o[] = 1; },
        function () use ($o) { $o[0] = 1; },
        function () use ($o) { unset($o[0]); },
        function () use ($o) { $o->x = 1; },
        function () use ($o) { unset($o->x); },
        function () use ($o) { $o->offsetSet(0, 1); },
        function () use ($o) { $o->offsetUnset(0); },
        function () use ($o) { @$o->x++; },
        function () use ($o) { $o->shift(); },
        function () use ($o) { $o->pop(); },
        function () use ($o) { $o->chunk(1); },
        function () use ($o) { $o->merge([1]); },
        function () use ($o) { $o->lock(); },
        function () use ($o) { (new ReflectionMethod('Threaded', 'lock'))->invoke($o); },
        function () use ($o) { foreach ($o as &$v); },
    ] as $i => $f) {
        try {
            $f();
            echo "$i was possible\n";
        } catch (Error $e) {
            $messages[$e->getMessage()][] = $i;
        }
    }
    var_dump($o->unlock());
    echo thrown(fn() => serialize($o)), "\n";
    @$o[1][] = 2;
    @$o->x[] = 2;
}
foreach ($messages as $m => $i) echo $m, ': ', count($i), "\n";
var_dump($q[0], isset($q[1]), isset($q[2]), $q->offsetExists(1), $q, $a);

/* a copy with its own elements and the same state */
$c = clone $q;
var_dump($c == $q, $c->take(), count($c), count($q));
$q->close();
$d = clone $q;
echo thrown(fn() => $d->put(1)), "\n";
$l = new Fhreads\Queue(1);
$l->put(1);
$l = clone $l;
var_dump($l->put(2, 0));
$b = clone $a;
var_dump($b->add(), $a->get());

/* others may still read it */
$t = new Threaded;
var_dump($t->merge($q), count($t));
$q = clone $c;
$sum = 0;
@array_walk($q, function ($v) use (&$sum) { $sum += $v['a']; });
$q->put(['a' => 10]);
@array_walk($q, function ($v) use (&$sum) { $sum += $v['a']; });
var_dump($sum);
?>
--EXPECT--
bool(false)
Exception
bool(false)
Exception
Fhreads\Queue can only be changed with its own methods: 14
An iterator cannot be used with foreach by reference: 2
Fhreads\Atomic can only be changed with its own methods: 14
int(1)
bool(true)
bool(false)
bool(true)
object(Fhreads\Queue)#1 (2) {
  [0]=>
  int(1)
  [1]=>
  array(1) {
    ["a"]=>
    int(1)
  }
}
object(Fhreads\Atomic)#2 (1) {
  ["value"]=>
  int(5)
}
bool(false)
int(1)
int(1)
int(2)
RuntimeException
bool(false)
int(6)
int(5)
bool(true)
int(2)
int(12)
