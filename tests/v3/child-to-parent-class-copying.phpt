--TEST--
A class only known to the child is transferred to the creator
--FILE--
<?php
class Foo extends Thread
{
    public $running = true;
    public $shared;

    public function run() {
        require __DIR__ . '/child-to-parent-class-copying.inc';

        $this->synchronized(function () {
            $this->shared['baseClass'] = new ExternalBaseClass();
            $this->notify();
            while ($this->running) {
                $this->wait();
            }
        });
    }
}

$foo = new Foo();
$foo->shared = new Threaded();
$foo->start();

$foo->synchronized(function () use ($foo) {
    while (!isset($foo->shared['baseClass'])) {
        $foo->wait();
    }
    var_dump(class_exists('ExternalBaseClass', false));
    $baseClass = $foo->shared['baseClass'];
    var_dump($baseClass->hello(), class_exists('ExternalBaseClass', false));
    $foo->running = false;
    $foo->notify();
});

$foo->join();
var_dump($foo->shared['baseClass']->hello());
?>
--EXPECT--
bool(false)
string(24) "ExternalBaseClass::hello"
bool(true)
string(24) "ExternalBaseClass::hello"
