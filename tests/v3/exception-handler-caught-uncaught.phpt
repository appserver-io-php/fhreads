--TEST--
Caught and uncaught exception with a handler (bug #493)
--FILE--
<?php
class Test extends Thread {
    public function run() {
        set_exception_handler(function ($ex) {
            var_dump('Uncaught', $ex->getMessage());
        });

        try {
            throw new \Exception('one');
        } catch (Throwable $ex) {
            var_dump('Caught', $ex->getMessage());
        }

        throw new \Exception('two');
    }
}

$test = new Test();
$test->start();
$test->join();
?>
--EXPECT--
string(6) "Caught"
string(3) "one"
string(8) "Uncaught"
string(3) "two"
