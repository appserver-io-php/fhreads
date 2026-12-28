--TEST--
Closure of a class included by the child
--FILE--
<?php
class Foo extends \Thread {
    public $running = true;
    public $shared;

    public function __construct(\Threaded $shared) {
        $this->shared = $shared;
    }

    public function run() {
        require __DIR__ . '/closure-delayed-include.inc';

        $this->synchronized(function () {
            $this->shared['loader'] = new ExternalClosureDefinition();
            $this->notify();
            while ($this->running) {
                $this->wait();
            }
        });
    }
}

$shared = new \Threaded();

$foo = new Foo($shared);
$foo->start();
$foo->synchronized(function () use ($foo, $shared) {
    while (!isset($shared['loader'])) {
        $foo->wait();
    }
    $shared['loader']->load();
    $foo->running = false;
    $foo->notify();
});
$foo->join();
?>
--EXPECT--
string(11) "Hello World"
