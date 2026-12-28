--TEST--
isset() and unset() of offsets
--FILE--
<?php
class Storage extends Threaded {
    public function run() {}
}

$storage = new Storage();
$storage->merge(range(1, 5));
var_dump($storage);

for ($i = 0; $i < 5; $i++) {
    var_dump(isset($storage[$i]));
    var_dump($storage[$i]);
    unset($storage[$i]);
    var_dump(isset($storage[$i]));
}
var_dump(count($storage));
?>
--EXPECTF--
object(Storage)#%d (5) {
  [0]=>
  int(1)
  [1]=>
  int(2)
  [2]=>
  int(3)
  [3]=>
  int(4)
  [4]=>
  int(5)
}
bool(true)
int(1)
bool(false)
bool(true)
int(2)
bool(false)
bool(true)
int(3)
bool(false)
bool(true)
int(4)
bool(false)
bool(true)
int(5)
bool(false)
int(0)
