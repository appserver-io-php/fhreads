--TEST--
Fhreads\Atomic: get, set, add, compareAndSet
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

$a = new Fhreads\Atomic;
var_dump($a->get(), $a->add(), $a->add(5), $a->add(-10), $a->set(40), $a->get());
var_dump($a->compareAndSet(1, 2), $a->get(), $a->compareAndSet(40, 41), $a->get());
$a = new Fhreads\Atomic(PHP_INT_MAX);
var_dump($a->add() === PHP_INT_MIN, $a->add(-1) === PHP_INT_MAX, $a->add(PHP_INT_MIN));
echo thrown(fn() => $a->add('x')), ' ', thrown(fn() => $a->set()), ' ', thrown(fn() => new Fhreads\Atomic([])), "\n";
echo json_encode($a), ' ', count($a), "\n";
var_dump(Fhreads\Atomic::from(function () {})->add());

/* as a member and an element of other objects */
$o = new Threaded;
$o->counter = new Fhreads\Atomic(1);
$q = new Fhreads\Queue;
$q->put($o->counter);
$q->take()->add();
var_dump($o->counter->get());
?>
--EXPECT--
int(0)
int(1)
int(6)
int(-4)
NULL
int(40)
bool(false)
int(40)
bool(true)
int(41)
bool(true)
bool(true)
int(-1)
TypeError ArgumentCountError TypeError
{"value":-1} 0
int(1)
int(2)
