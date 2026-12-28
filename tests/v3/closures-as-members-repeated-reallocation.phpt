--TEST--
1000 tasks with a closure each
--FILE--
<?php
class TestClosure extends \Threaded {
    protected $closure;

    function __construct($closure) {
        $this->closure = $closure;
    }
    public function run() {
        ($this->closure)();
    }
}
$worker = new Worker();
$worker->start();
for ($count = 0; $count < 1000; $count++) {
    $worker->stack(new TestClosure(function () {}));
    while ($worker->collect());
}
$worker->shutdown();
var_dump('ok');
?>
--EXPECT--
string(2) "ok"
