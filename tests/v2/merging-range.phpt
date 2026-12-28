--TEST--
Threaded::merge() with an array
--FILE--
<?php
class Storage extends Threaded {
    public function run() {}
}

$storage = new Storage();
$storage->merge(range("0", "3"));
var_dump(count($storage));
?>
--EXPECT--
int(4)
