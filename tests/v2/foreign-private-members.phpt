--TEST--
Private members of plain objects stored in a thread (bug #32)
--FILE--
<?php
class MY {
    private $test = "Hello World";

    public function getTest() {
        return $this->test;
    }
}

class TEST extends Thread {
    public $my;

    public function __construct($my) {
        $this->my = $my;
    }

    public function run() {
        printf("TEST: %s\n", $this->my->getTest());
    }
}

$my = new MY();
$test = new TEST($my);
$test->start();
$test->join();
?>
--EXPECT--
TEST: Hello World
