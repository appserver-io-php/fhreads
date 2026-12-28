--TEST--
run() called without start() is a normal method call
--FILE--
<?php
class T extends Thread {
    public function run() {
        var_dump(Thread::getCurrentThread() === $this, $this->isStarted());
        return 'returned';
    }
}
$t = new T;
var_dump($t->run());
?>
--EXPECT--
bool(false)
bool(false)
string(8) "returned"
