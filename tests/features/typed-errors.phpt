--TEST--
Typed members refuse wrong values
--FILE--
<?php
class T extends Thread {
    public int $int = 1;
    public ?Threaded $threaded = null;
    public array $array = [];
    public int $uninitialized;

    public function check() {
        foreach ([
            fn() => $this->int = 'abc',
            fn() => $this->int = null,
            fn() => $this->int = PHP_INT_MAX + 1,
            fn() => $this->threaded = new stdClass,
            fn() => $this->array = 'x',
            fn() => $this['int'] = [],
            fn() => $this->int .= 'x',
            fn() => $this->uninitialized,
        ] as $f) {
            try {
                $f();
                echo "accepted\n";
            } catch (Error $e) {
                echo get_class($e), ': ', $e->getMessage(), "\n";
            }
        }
        var_dump($this->int, $this->threaded, $this->array, isset($this->uninitialized), count($this));
    }

    public function run() {
        $this->check();
    }
}

$t = new T;
$t->check();
echo "--\n";
$t->start();
$t->join();
$t->uninitialized = 3;
var_dump($t->uninitialized, count($t));
?>
--EXPECTF--
TypeError: Cannot assign string to property T::$int of type int
TypeError: Cannot assign null to property T::$int of type int
TypeError: Cannot assign float to property T::$int of type int
TypeError: Cannot assign stdClass to property T::$threaded of type ?Threaded
TypeError: Cannot assign string to property T::$array of type array
TypeError: Cannot assign array to property T::$int of type int
TypeError: Cannot assign string to property T::$int of type int
Error: Typed property T::$uninitialized must not be accessed before initialization
int(1)
NULL
array(0) {
}
bool(false)
int(3)
--
TypeError: Cannot assign string to property T::$int of type int
TypeError: Cannot assign null to property T::$int of type int
TypeError: Cannot assign float to property T::$int of type int
TypeError: Cannot assign stdClass to property T::$threaded of type ?Threaded
TypeError: Cannot assign string to property T::$array of type array
TypeError: Cannot assign array to property T::$int of type int
TypeError: Cannot assign string to property T::$int of type int
Error: Typed property T::$uninitialized must not be accessed before initialization
int(1)
NULL
array(0) {
}
bool(false)
int(3)
int(3)
int(4)
