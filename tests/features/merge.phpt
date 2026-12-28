--TEST--
merge(): sources, overwrite and int keys
--FILE--
<?php
$t = new Threaded;
var_dump($t->merge([1, 2, 'k' => 'v']));
$t->merge([3 => 'three', 0 => 'zero', 'k' => 'w']);
echo json_encode(iterator_to_array($t)), "\n";
$t->merge([0 => 'no', 'k' => 'no', 'new' => 'yes'], false);
echo json_encode(iterator_to_array($t)), "\n";

$t->merge($t);
$t->merge([]);
var_dump(count($t));

$other = new Threaded;
$other->object = new Threaded;
$other->object->n = 1;
$t->merge($other);
var_dump($t->object === $other->object, count($other));
?>
--EXPECT--
bool(true)
{"0":"zero","1":2,"k":"w","3":"three"}
{"0":"zero","1":2,"k":"w","3":"three","new":"yes"}
int(5)
bool(true)
int(1)
