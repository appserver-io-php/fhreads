--TEST--
Statics of a task class with an unknown parent
--FILE--
<?php
$worker = new \Worker();
$worker->start();

class TestAsyncTask extends ManInTheMiddle {
    public static $destroyed = false;

    public function run()
    {
        var_dump(self::$destroyed);
    }
}

abstract class ManInTheMiddle extends \Threaded {}

$worker->stack(new TestAsyncTask());
while ($worker->collect()) {
    usleep(100);
}
$worker->shutdown();
?>
--EXPECT--
bool(false)
