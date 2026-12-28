--TEST--
A closure as shutdown function of a thread (#204)
--FILE--
<?php
class Test extends Thread {
    public function run() {
        register_shutdown_function(function () {
            var_dump(new stdClass());
        });
        echo "run\n";
    }
}

$test = new Test();
$test->start();
$test->join();
?>
--EXPECTF--
run
object(stdClass)#%d (0) {
}
