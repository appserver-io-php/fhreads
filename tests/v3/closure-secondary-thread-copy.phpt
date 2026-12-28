--TEST--
Closure of a class that was already copied once
--FILE--
<?php
class SubThread extends Thread
{
    public function run()
    {
        $this->testFunction();
    }

    public function testFunction()
    {
        (function () { echo "sub\n"; })();
    }
}

$thread = new class extends Thread {
    public function run()
    {
        $thread = new SubThread();
        $thread->start(PTHREADS_INHERIT_NONE) && $thread->join();
    }
};

$thread->start() && $thread->join();
?>
--EXPECT--
sub
