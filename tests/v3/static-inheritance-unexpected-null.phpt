--TEST--
Static member redeclared by a subclass (gh bug #585)
--FILE--
<?php
class A {
    public static $var = 'A';

    public function gVar() {
        return static::$var;
    }
}

class B extends A {
    public static $var = 'B';
}

class thr extends Thread {
    public function run() {
        var_dump((new A())->gVar(), (new B())->gVar());
    }
}

$thr = new thr();
$thr->start();
$thr->join();
?>
--EXPECT--
string(1) "A"
string(1) "B"
