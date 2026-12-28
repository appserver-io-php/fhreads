--TEST--
Errors and uncaught exceptions of tasks are printed
--FILE--
<?php
function throwException() {
    throw new \Exception("Exception");
}

function undefined() {
    if ($a === true);
}

$w = new \Worker();
$w->start();

$w->stack(new class extends \Threaded {
    public function run() {
        throwException();
    }
});

$w->stack(new class extends \Threaded {
    public function run() {
        undefined();
    }
});

$w->shutdown();
?>
--EXPECTF--
Fatal error: Uncaught Exception: Exception in %s:%d
Stack trace:
#0 %s(%d): throwException()
%A
  thrown in %s on line %d

Warning: Undefined variable $a in %s on line %d
