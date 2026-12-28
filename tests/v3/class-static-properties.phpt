--TEST--
Static members of every storable type (gh bug #570)
--FILE--
<?php
class Test extends Threaded {
    public static $scalar = "one";
    public static $array = [1, 2, 3];
    public static $nested = [[1, 2, 3], [4, 5, 6]];
    public static $threaded;
    public static $object;
    public static $closure;
    public static $stream;
    public static $mixed;
}

Test::$threaded = new Threaded;
Test::$threaded['x'] = 1;
Test::$object = new stdClass;
Test::$object->y = 2;
Test::$closure = function () {
    return [1, 2, 3];
};
Test::$stream = fopen(__FILE__, "r");
Test::$mixed = [new Threaded, new stdClass, [new Threaded, new stdClass]];

$test = new class extends Thread {
    public function run() {
        var_dump(Test::$scalar === "one");
        var_dump(Test::$array === [1, 2, 3]);
        var_dump(Test::$nested === [[1, 2, 3], [4, 5, 6]]);
        var_dump(Test::$threaded instanceof Threaded, Test::$threaded['x']);
        Test::$threaded['x'] = 3;
        var_dump(Test::$object->y);
        Test::$object->y = 3;
        var_dump((Test::$closure)() === [1, 2, 3]);
        var_dump(is_resource(Test::$stream));
        var_dump(Test::$mixed[2][0] instanceof Threaded, Test::$mixed[2][1] instanceof stdClass);
    }
};

$test->start() && $test->join();
echo "creator\n";
var_dump(Test::$threaded['x'], Test::$object->y);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
int(1)
int(2)
bool(true)
bool(true)
bool(true)
bool(true)
creator
int(3)
int(2)
