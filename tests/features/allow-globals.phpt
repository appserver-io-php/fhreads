--TEST--
PTHREADS_ALLOW_GLOBALS: Threaded objects are shared, everything else is copied
--FILE--
<?php
class T extends Thread {
    public function run() {
        if (!isset($GLOBALS['threaded'])) {
            var_dump(array_key_exists('scalar', $GLOBALS));
            return;
        }
        global $scalar, $array, $threaded, $plain, $closure;
        var_dump($scalar, $array, $plain->n, $closure(2));
        $threaded->n = 2;
        $scalar = 'changed';
        $array[] = 'changed';
        $plain->n = 'changed';
        $GLOBALS['new'] = 1;
    }
}
$scalar = 1;
$array = ['x'];
$threaded = new Threaded;
$threaded->n = 1;
$plain = new stdClass;
$plain->n = 1;
$closure = fn($x) => $x * 2;
$generator = (function () { yield 1; })();

$t = new T;
$t->start(PTHREADS_INHERIT_ALL | PTHREADS_ALLOW_GLOBALS);
$t->join();
var_dump($scalar, count($array), $threaded->n, $plain->n, isset($new));

$t = new T;
$t->start();
$t->join();
?>
--EXPECT--
int(1)
array(1) {
  [0]=>
  string(1) "x"
}
int(1)
int(4)
int(1)
int(1)
int(2)
int(1)
bool(false)
bool(false)
