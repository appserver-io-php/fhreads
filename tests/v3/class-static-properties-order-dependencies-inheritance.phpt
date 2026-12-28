--TEST--
Static member holding an object of a subclass (gh bug #666)
--FILE--
<?php
class SecondClass extends FirstClass {}
class FirstClass extends \Threaded
{
    public static $prop = [];
}

FirstClass::$prop[] = new SecondClass();

$thread = new class extends Thread {
    public function run() {
        var_dump(FirstClass::$prop);
    }
};

$thread->start() && $thread->join();
?>
--EXPECTF--
array(1) {
  [0]=>
  object(SecondClass)#%d (0) {
  }
}
