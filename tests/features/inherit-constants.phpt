--TEST--
PTHREADS_INHERIT_CONSTANTS with values of every type
--FILE--
<?php
enum E { case One; }
class T extends Thread {
    public function run() {
        if (!defined('SCALAR')) {
            echo "not defined\n";
            return;
        }
        var_dump(SCALAR, NESTED === ['a' => [1, 2.5]], constant('Name\Space\X'), Name\Space\ENUMERATION === E::One);
        define('CHILD', 1);
    }
}
const SCALAR = 'scalar';
const NESTED = ['a' => [1, 2.5]];
define('Name\Space\X', 'x');
define('Name\Space\ENUMERATION', E::One);
foreach ([PTHREADS_INHERIT_ALL, PTHREADS_INHERIT_CONSTANTS | PTHREADS_INHERIT_CLASSES, PTHREADS_INHERIT_ALL & ~PTHREADS_INHERIT_CONSTANTS] as $options) {
    $t = new T;
    $t->start($options);
    $t->join();
}
var_dump(defined('CHILD'));
?>
--EXPECT--
string(6) "scalar"
bool(true)
string(1) "x"
bool(true)
string(6) "scalar"
bool(true)
string(1) "x"
bool(true)
not defined
bool(false)
