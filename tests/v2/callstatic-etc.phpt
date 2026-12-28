--TEST--
__callStatic of an inherited class (bug #34)
--FILE--
<?php
class Test {
    public static function __callStatic($name, $args) {
        var_dump($name, $args);
    }
}

class UserThread extends Thread {
    public function run() {
        Test::called_func("argument");
    }
}

$thread = new UserThread;
$thread->start();
$thread->join();
?>
--EXPECT--
string(11) "called_func"
array(1) {
  [0]=>
  string(8) "argument"
}
