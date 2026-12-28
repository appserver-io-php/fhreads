--TEST--
Static variables of methods (gh issue #501)
--FILE--
<?php
class Test extends Threaded
{
    public function method()
    {
        static $string = 'value';
        static $int = 1;
        static $array = [1, 2, 3];

        var_dump($string, $int, $array === [1, 2, 3]);
    }
}
$objInstance = new Test();
$objInstance->method();

$objThread = new class extends Thread
{
    public function run()
    {
        $objInstance = new Test();
        $objInstance->method();
    }
};

$objThread->start();
$objThread->join();
?>
--EXPECT--
string(5) "value"
int(1)
bool(true)
string(5) "value"
int(1)
bool(true)
