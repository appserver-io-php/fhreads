--TEST--
An object stays usable after its creating thread has ended
--FILE--
<?php
class O extends Threaded {
    public function run() {}
}

class T extends Thread {
    public $o;

    public function run() {
        $this->o = new O();
        $this->o["data"] = true;
    }
}

$t = new T();
$t->start();
$t->join();

var_dump($t->o);
?>
--EXPECTF--
object(O)#%d (1) {
  ["data"]=>
  bool(true)
}
