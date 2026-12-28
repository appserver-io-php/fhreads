--TEST--
The destructor of a member's old value releases the variable that was assigned
--FILE--
<?php
class A extends Threaded { public $m; }
class X extends Threaded {
    public function __destruct() {
        unset($GLOBALS['v']);
        $GLOBALS['junk'] = [str_repeat('j', 5), str_repeat('j', 5)];
    }
}
$v = str_repeat('v', 5);
$ref = &$v; /* $v is a reference that nobody else has */
unset($ref);
$o = new A;
$o->m = new X;
$result = $o->m = $v;
var_dump($result, $o->m);
?>
--EXPECT--
string(5) "vvvvv"
string(5) "vvvvv"
