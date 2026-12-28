--TEST--
A cycle that is dropped by unsetting a member is found as well
--FILE--
<?php
class N extends Threaded { public $o; }
$h = new Threaded;
$a = new N;
$b = new N;
$a->o = $b;
$b->o = $a;
$h->a = $a;
unset($a, $b);
var_dump(gc_collect_cycles());
unset($h->a);
var_dump(gc_collect_cycles());
?>
--EXPECT--
int(0)
int(2)
