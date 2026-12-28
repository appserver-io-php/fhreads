--TEST--
Private static holding an object of a class declared later (#665)
--FILE--
<?php
class SystemLoader extends \Threaded
{
    private static $objConfig = null;

    public static function getConfig()
    {
        return self::$objConfig ??= new SystemLoaderConfig();
    }
}

class SystemLoaderConfig extends \Threaded {}

SystemLoader::getConfig();

class Test extends Thread {
    public function run() {
        var_dump(get_class(SystemLoader::getConfig()));
    }
}

$objTestThread = new Test();
$objTestThread->start();
$objTestThread->join();
?>
--EXPECT--
string(18) "SystemLoaderConfig"
