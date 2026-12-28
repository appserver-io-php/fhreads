--TEST--
Anonymous class extending a class with traits and all magic methods
--FILE--
<?php
/** c */
class C extends Threaded
{
    use T1, T2 {
        T2::t insteadof T1;
        T1::t as t2;
    }
    const C = 0;
    public $c2 = 2;
    public function __construct() {}
    public function __destruct() {}
    public function __call($a, $b) {}
    public static function __callStatic($a, $b) {}
    public function __set($p, $v) {}
    public function __isset($p) {}
    public function __unset($p) {}
    public function __toString(): string { return ''; }
    public function __invoke() {}
    public static function __set_state($ps) {}
    public function __clone() {}
    public function run() { var_dump(self::C, $this->c2, $this->t(), $this->t2()); }
}

trait T1 { function t() { return __METHOD__; } }
trait T2 { function t() { return __METHOD__; } }

$w = new Worker();
$w->start();
$w->stack(/** b */new class extends C {});
$w->shutdown();
?>
--EXPECT--
int(0)
int(2)
string(5) "T2::t"
string(5) "T1::t"
