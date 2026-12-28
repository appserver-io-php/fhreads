--TEST--
Constant array
--FILE--
<?php
const CONSTANT_ARRAY = ['ok', ['nested' => 1.5]];

class Test extends Thread {
    public function run() {
        var_dump(CONSTANT_ARRAY[0], CONSTANT_ARRAY[1]['nested']);
    }
}

$test = new Test();
$test->start();
$test->join();
?>
--EXPECT--
string(2) "ok"
float(1.5)
