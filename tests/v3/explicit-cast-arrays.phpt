--TEST--
Arrays stay arrays
--FILE--
<?php
$threaded = new Threaded();

$threaded->member = (array) ["hello", "world"];

var_dump($threaded);

$threaded->member = new Threaded;
$threaded->member[0] = (array) ["hello", "world"];

var_dump($threaded);
?>
--EXPECTF--
object(Threaded)#%d (1) {
  ["member"]=>
  array(2) {
    [0]=>
    string(5) "hello"
    [1]=>
    string(5) "world"
  }
}
object(Threaded)#%d (1) {
  ["member"]=>
  object(Threaded)#%d (1) {
    [0]=>
    array(2) {
      [0]=>
      string(5) "hello"
      [1]=>
      string(5) "world"
    }
  }
}
