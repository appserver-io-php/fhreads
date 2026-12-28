--TEST--
A caught exception does not reach the exception handler (bug #498)
--FILE--
<?php
class Test extends Thread {
    public function run() {
        set_exception_handler(function ($e) {
            var_dump('Uncaught', $e->getMessage());
        });

        try {
            self::processClassMethods();
        } catch (\Throwable $e) {
            var_dump('Caught', $e->getMessage(), $e->getTrace()[0]['function']);
        }
    }

    public static function processClassMethods() {
        throw new \Exception('nested');
    }
}
$test = new Test();
$test->start();
$test->join();
?>
--EXPECT--
string(6) "Caught"
string(6) "nested"
string(19) "processClassMethods"
