--TEST--
Casting to array
--FILE--
<?php
class Test extends Threaded {
    public function run() {}
}

$t = new Test();
$t[] = "one";
$t[] = "two";
$t["three"] = "three";

$normal = (array) $t;
var_dump($normal);
?>
--EXPECT--
array(3) {
  [0]=>
  string(3) "one"
  [1]=>
  string(3) "two"
  ["three"]=>
  string(5) "three"
}
