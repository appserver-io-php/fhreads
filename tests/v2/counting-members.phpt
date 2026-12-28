--TEST--
count() of a Threaded object
--FILE--
<?php
class Test extends Threaded {
    public function run() {}
}

$t = new Test();
$t[] = "one";
$t[] = "two";
$t["three"] = "three";
var_dump(count($t));
var_dump($t->count());
?>
--EXPECT--
int(3)
int(3)
