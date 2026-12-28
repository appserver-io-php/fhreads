--TEST--
chunk(), shift() and pop() with mixed keys
--FILE--
<?php
$t = new Threaded;
$t->merge(['a' => 1, 'b' => 2, 7 => 3, 'c' => 4, 8 => 5, 9 => 6]);
var_dump($t->shift(), $t->pop());
echo json_encode($t->chunk(2, true)), "\n";
echo json_encode($t->chunk(100)), "\n";
var_dump(count($t), $t->chunk(3), $t->shift(), $t->pop());
$t[] = null;
$t[] = false;
var_dump(count($t), $t->shift(), $t->shift(), count($t));
?>
--EXPECT--
int(1)
int(6)
{"b":2,"7":3}
[4,5]
int(0)
array(0) {
}
NULL
NULL
int(2)
NULL
bool(false)
int(0)
