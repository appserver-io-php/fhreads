--TEST--
Shared default arrays and changed objects do not stop the cycle collector
--FILE--
<?php
class A extends Threaded { public $a = [1]; public $o; }
function cycles($class, $n) {
    for ($i = 0; $i < $n; $i++) { $x = new $class; $y = new $class; $x->o = $y; $y->o = $x; }
}
cycles('A', 3);
var_dump(gc_collect_cycles());
$x = new A;
$x->a = [str_repeat('x', 10)];
$y = clone $x;
$x->o = $y;
$y->o = $x;
unset($x, $y);
var_dump(gc_collect_cycles());
cycles('Threaded', 5);
var_dump(gc_collect_cycles());
?>
--EXPECT--
int(6)
int(2)
int(10)
