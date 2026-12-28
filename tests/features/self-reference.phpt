--TEST--
An object that contains itself
--FILE--
<?php
$t = new Threaded;
$t->self = $t;
$t->n = 1;
var_dump($t->self->self->n, $t->self === $t);
var_dump($t);
foreach ($t as $key => $value) {
    echo $key, "\n";
}
unset($t->self);
var_dump(count($t));
?>
--EXPECTF--
int(1)
bool(true)
object(Threaded)#%d (2) {
  ["self"]=>
  *RECURSION*
  ["n"]=>
  int(1)
}
self
n
int(1)
