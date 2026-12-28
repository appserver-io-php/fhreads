--TEST--
Inherited class constant with PTHREADS_INHERIT_NONE
--FILE--
<?php
class baseTest extends \Thread {
    const TEST_CONSTANT = 0x00;

    public function test() {
        $this->synchronized(function () {
            var_dump("Constant: " . self::TEST_CONSTANT);
        });
    }
}

class testClass extends baseTest {
    public function run() {
        $this->test();
    }
}

$x = new testClass();
$x->start(PTHREADS_INHERIT_NONE);
$x->join();
?>
--EXPECT--
string(11) "Constant: 0"
