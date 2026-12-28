--TEST--
Default values of declared members
--FILE--
<?php
class Test extends Thread {
    public function run() {
        var_dump($this);
    }

    public function reverse() {
        $this->string = strrev($this->string);
    }

    protected $string = "hello world";
    protected $array  = array(1, 2, 3);
    private $pstring  = "world hello";
    private $parray   = array(3, 2, 1);
    protected static $nocopy = true;
}

$test = new Test();
$test->reverse();
$test->start();
$test->join();
?>
--EXPECTF--
object(Test)#%d (4) {
  ["string"%S]=>
  string(11) "dlrow olleh"
  ["array"%S]=>
  array(3) {
    [0]=>
    int(1)
    [1]=>
    int(2)
    [2]=>
    int(3)
  }
  ["pstring"%S]=>
  string(11) "world hello"
  ["parray"%S]=>
  array(3) {
    [0]=>
    int(3)
    [1]=>
    int(2)
    [2]=>
    int(1)
  }
}
