--TEST--
A plain object member is a copy on every write and read
--FILE--
<?php
$t = new Threaded;
$o = new stdClass;
$o->n = 1;
$t->o = $o;

$o->n = 2;
var_dump($t->o->n);

$read = $t->o;
$read->n = 3;
var_dump($t->o->n);

$t->o->n = 4;
var_dump($t->o->n);

$t->o = $read;
var_dump($t->o->n);
?>
--EXPECT--
int(1)
int(1)
int(1)
int(3)
