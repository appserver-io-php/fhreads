--TEST--
Current static values of the thread class with PTHREADS_INHERIT_NONE
--FILE--
<?php
class T extends Thread {
    private static $autoloadPath = 'def';

    public function __construct() {
        self::$autoloadPath = 'abc';
    }

    public function run() {
        var_dump(self::$autoloadPath);
    }
}

$thread = new T();
$thread->start(PTHREADS_INHERIT_NONE) && $thread->join();
?>
--EXPECT--
string(3) "abc"
