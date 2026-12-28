--TEST--
__get in the parent of an unbound anonymous class
--FILE--
<?php
class T2 extends Threaded
{
    public function __get($p) {}

    public function run()
    {
        var_dump($this->prop);
    }
}

$w = new Worker();
$w->start();
$w->stack(new class extends T2 {});
$w->shutdown();
?>
--EXPECT--
NULL
