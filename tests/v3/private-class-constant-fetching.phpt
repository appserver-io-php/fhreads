--TEST--
Private class constants
--FILE--
<?php
class A
{
    private const A = 1;
    private const B = [2, []];
    private const C = true;
    private const D = false;
    private const E = 1.1;
    private const F = 'a';

    public static function getA()
    {
        var_dump(static::A, static::B === [2, []], static::C, static::D, static::E, static::F);
    }
}

$t = new class extends Thread {
    public function run()
    {
        A::getA();
    }
};

$t->start() && $t->join();
?>
--EXPECT--
int(1)
bool(true)
bool(true)
bool(false)
float(1.1)
string(1) "a"
