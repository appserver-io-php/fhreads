--TEST--
Bound variables of a closure given to a thread
--FILE--
<?php
class TestThread extends \Thread
{
    private $function;

    public function __construct(callable $function)
    {
        $this->function = $function;
    }

    public function run()
    {
        $function = $this->function;
        $function();
    }
}

$scalar = 1;
$string = "thing";
$res = fopen(__FILE__, "r");
$threaded = new Threaded();
$closure = function () {
    echo "hi\n";
};
$array = [1, 2, 3];
$std = new stdClass;
$std->member = 'copied';

$thread = new TestThread(function () use ($scalar, $string, $res, $threaded, $closure, $array, $std) {
    var_dump($scalar, $string, is_resource($res), get_class($threaded));
    $closure();
    var_dump($array === [1, 2, 3], $std->member);
});
$thread->start();
$thread->join();
?>
--EXPECT--
int(1)
string(5) "thing"
bool(true)
string(8) "Threaded"
hi
bool(true)
string(6) "copied"
