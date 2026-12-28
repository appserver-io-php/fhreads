--TEST--
Class constant with PTHREADS_INHERIT_NONE
--FILE--
<?php
class testClass extends \Thread {
    const TEST_CONSTANT = 0x00;

    public function run() {
        var_dump('works', self::TEST_CONSTANT);
    }
}

$x = new testClass();
$x->start(PTHREADS_INHERIT_NONE);
$x->join();
?>
--EXPECT--
string(5) "works"
int(0)
