--TEST--
One object used twice in an array stays one object
--FILE--
<?php
$o = new stdClass;
$o->n = 1;

$t = new Threaded;
$t->array = ['a' => $o, 'b' => [$o]];

$copy = $t->array;
var_dump($copy['a'] === $copy['b'][0], $copy['a'] === $o);
$copy['a']->n = 2;
var_dump($copy['b'][0]->n, $o->n, $t->array['a']->n);
?>
--EXPECT--
bool(true)
bool(false)
int(2)
int(1)
int(1)
