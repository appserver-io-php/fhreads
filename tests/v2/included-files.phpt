--TEST--
require_once of a file already included by the creator
--FILE--
<?php
define("INC", __DIR__ . "/includeme.inc");

include(INC);
class TestThread extends Thread {
    public function run() {
        require_once(INC);
        if (!function_exists("myTestFunc")) {
            printf("FAILED\n");
        } else {
            printf("OK\n");
        }
    }
}
$test = new TestThread();
$test->start();
$test->join();
?>
--EXPECT--
OK
