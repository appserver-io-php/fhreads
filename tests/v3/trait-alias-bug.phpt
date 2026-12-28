--TEST--
Trait method with changed visibility
--FILE--
<?php
trait A {
    protected function x() { return 'x'; }
}

class B {
    use A {
        x as public;
    }
}

class My extends Thread {
    function run() {
        var_dump(Thread::getCurrentThreadId() === $this->getThreadId());
        var_dump((new B)->x());
    }
}

$a = new My();
$a->start();
$a->join();
?>
--EXPECT--
bool(true)
string(1) "x"
