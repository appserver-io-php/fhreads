--TEST--
Doc comments are available in threads
--FILE--
<?php
/**
* Comment
* @package package
*/
class T extends Thread {
    /**
    * @var testing
    */
    public $content;
    /**
    * Method comment
    * @doc comment
    * @package package
    * @subpackage subpackage
    */
    public function run() {
        $reflect = new ReflectionMethod("T", "run");
        var_dump($reflect);
        var_dump($reflect->getDocComment());
    }
}

$t = new T();
$t->start();
$t->join();

$reflect = new ReflectionMethod("T", "run");
var_dump($reflect);
var_dump($reflect->getDocComment());
?>
--EXPECTF--
object(ReflectionMethod)#%d (2) {
  ["name"]=>
  string(3) "run"
  ["class"]=>
  string(1) "T"
}
string(102) "/**
    * Method comment
    * @doc comment
    * @package package
    * @subpackage subpackage
    */"
object(ReflectionMethod)#%d (2) {
  ["name"]=>
  string(3) "run"
  ["class"]=>
  string(1) "T"
}
string(102) "/**
    * Method comment
    * @doc comment
    * @package package
    * @subpackage subpackage
    */"
