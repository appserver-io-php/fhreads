--TEST--
User exception handler set inside a thread
--FILE--
<?php
class ExceptionHandler
{
    static public function handle(Exception $e)
    {
        var_dump(get_class($e), $e->getMessage(), $e->getTrace()[0]['function'], $e->getTrace()[0]['class']);
    }
}

class ExceptionThread extends Thread
{
    public function traceable() {
        throw new Exception("thrown");
    }

    public function run()
    {
        set_exception_handler(array("ExceptionHandler", "handle"));

        $this->traceable();
    }
}

$t = new ExceptionThread();
$t->start();
$t->join();
echo "done\n";
?>
--EXPECT--
string(9) "Exception"
string(6) "thrown"
string(9) "traceable"
string(15) "ExceptionThread"
done
