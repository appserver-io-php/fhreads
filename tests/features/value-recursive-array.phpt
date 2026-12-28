--TEST--
A recursive array is refused or stored, but does not crash
--FILE--
<?php
$array = ['x' => 1];
$array['self'] = &$array;

$t = new Threaded;
$t->before = 1;
try {
    $t->array = $array;
    var_dump($t->array['x']);
} catch (RuntimeException $e) {
    var_dump(1);
}
var_dump($t->before);
unset($array['self']);
?>
--EXPECT--
int(1)
int(1)
