--TEST--
A member object without any other reference
--FILE--
<?php
class O extends Threaded {
    public function run() {}
}

class T extends Thread {
    public $t;

    public function __construct() {
        $this->t = new O();
    }

    public function run() {}
}

var_dump(new T());
?>
--EXPECTF--
object(T)#%d (1) {
  ["t"]=>
  object(O)#%d (0) {
  }
}
