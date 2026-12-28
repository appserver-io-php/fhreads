--TEST--
PTHREADS_INHERIT_FUNCTIONS
--FILE--
<?php
class T extends Thread {
    public function run() {
        if (!function_exists('fibonacci')) {
            echo "not defined\n";
            return;
        }
        var_dump(fibonacci(10), with_static(), with_static(), iterator_to_array(generate(3)));
    }
}
function fibonacci(int $n): int {
    return $n < 2 ? $n : fibonacci($n - 1) + fibonacci($n - 2);
}
function with_static() {
    static $n = 0;
    return ++$n;
}
function generate($n) {
    yield from range(1, $n);
}
with_static();
foreach ([PTHREADS_INHERIT_FUNCTIONS, PTHREADS_INHERIT_ALL & ~PTHREADS_INHERIT_FUNCTIONS] as $options) {
    $t = new T;
    $t->start($options);
    $t->join();
}
?>
--EXPECT--
int(55)
int(2)
int(3)
array(3) {
  [0]=>
  int(1)
  [1]=>
  int(2)
  [2]=>
  int(3)
}
not defined
