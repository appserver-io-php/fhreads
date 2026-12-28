--TEST--
A reference to a member is a reference to a copy
--FILE--
<?php
class T extends Threaded {
    public $n = 1;
}
$t = new T;
$r = &$t->n;
$r = 2;
var_dump($t->n);
?>
--EXPECTF--
Notice: Indirect modification of overloaded property T::$n has no effect in %s on line %d
int(1)
