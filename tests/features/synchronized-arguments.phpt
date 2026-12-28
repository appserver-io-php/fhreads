--TEST--
synchronized() passes arguments and returns the result
--FILE--
<?php
class T extends Threaded {
    public function add($a, $b) { return $a + $b; }
    public function runMethod() { return $this->synchronized([$this, 'add'], 3, 4); }
}
$t = new T;
var_dump($t->synchronized(function (...$args) { return count($args); }));
var_dump($t->synchronized(function (...$args) { return $args; }, 1, 'two', [3]));
var_dump($t->synchronized('strtoupper', 'abc'));
var_dump($t->runMethod());
var_dump($t->synchronized(function () {}));
var_dump($t->synchronized(function ($x) use ($t) { return $x === $t; }, $t));
?>
--EXPECT--
int(0)
array(3) {
  [0]=>
  int(1)
  [1]=>
  string(3) "two"
  [2]=>
  array(1) {
    [0]=>
    int(3)
  }
}
string(3) "ABC"
int(7)
NULL
bool(true)
