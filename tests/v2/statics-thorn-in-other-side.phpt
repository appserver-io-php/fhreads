--TEST--
Statics of the creator are not touched by starting a thread
--FILE--
<?php
class StaticClass {
    public static $list = array();
    public static $test;
    public static $testObject;

    public function __construct() {
        self::$list[] = $this;
        self::$test = "randomvalue";
    }
}

class ThreadClass extends Thread {
    public function run() {
        StaticClass::$list = null;
        StaticClass::$test = null;
        StaticClass::$testObject = null;
    }
}

new StaticClass;
StaticClass::$testObject = new StaticClass;
echo "BEFORE:\n";
var_dump(StaticClass::$list, StaticClass::$test, StaticClass::$testObject);
echo "\n";
$object = StaticClass::$testObject;

$thread = new ThreadClass;
$thread->start();
$thread->join();

echo "AFTER\n";
var_dump(StaticClass::$list, StaticClass::$test, StaticClass::$testObject);
var_dump(StaticClass::$testObject === $object, StaticClass::$list[1] === $object);
?>
--EXPECTF--
BEFORE:
array(2) {
  [0]=>
  object(StaticClass)#%d (0) {
  }
  [1]=>
  object(StaticClass)#%d (0) {
  }
}
string(11) "randomvalue"
object(StaticClass)#%d (0) {
}

AFTER
array(2) {
  [0]=>
  object(StaticClass)#%d (0) {
  }
  [1]=>
  object(StaticClass)#%d (0) {
  }
}
string(11) "randomvalue"
object(StaticClass)#%d (0) {
}
bool(true)
bool(true)
