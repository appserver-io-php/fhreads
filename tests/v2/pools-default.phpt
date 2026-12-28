--TEST--
Pool defaults
--FILE--
<?php
class Work extends Threaded {
    public function run() {
        var_dump(get_class($this), $this->worker instanceof Worker);
    }
}

$pool = new Pool(1);
$pool->submit(new Work());
$pool->shutdown();

var_dump($pool);
?>
--EXPECTF--
string(4) "Work"
bool(true)
object(Pool)#%d (6) {
  ["size":protected]=>
  int(1)
  ["class":protected]=>
  string(6) "Worker"
  ["workers":protected]=>
  array(0) {
  }
  ["work":protected]=>
  array(1) {
    [0]=>
    object(Work)#%d (%d) {%A
    }
  }
  ["ctor":protected]=>
  %A
  ["last":protected]=>
  int(1)
}
