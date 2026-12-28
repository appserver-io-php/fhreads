--TEST--
Worker started with PTHREADS_INHERIT_NONE runs an unknown task class
--FILE--
<?php
$worker = new Worker();
$worker->start(PTHREADS_INHERIT_NONE);
$worker->stack(new Testing());
$worker->shutdown();

class Testing extends Threaded
{
    const MY_VAR = "Testing";

    public function run()
    {
        var_dump(self::MY_VAR);
    }
}
?>
--EXPECT--
string(7) "Testing"
