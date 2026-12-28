--TEST--
static:: and self:: (bug #210)
--FILE--
<?php
class testbug extends Thread
{
    public static $somevar = 123;

    function __construct()
    {
        var_dump(self::$somevar);
        var_dump(static::$somevar);
    }

    public function run()
    {
        var_dump(self::$somevar);
        var_dump(static::$somevar);
    }
}

$testbug = new testbug;
$testbug->start();
$testbug->join();
?>
--EXPECT--
int(123)
int(123)
int(123)
int(123)
