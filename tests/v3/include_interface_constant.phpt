--TEST--
Constants of an autoloaded interface
--FILE--
<?php
class AutoLoader {
    public function __construct() {
        spl_autoload_register(array($this, 'loadClass'));
    }

    private function loadClass() {
        require __DIR__ . '/include_interface_constant.inc';
    }
}
new AutoLoader();

class MyClass implements ExternalConstantsInterface {}

var_dump(MyClass::BUZZ);

class MyThread extends Thread {
    public function run() {
        var_dump(MyClass::BUZZ, ExternalConstantsInterface::BUZZ);
    }
}

$thread = new MyThread();
$thread->start(PTHREADS_INHERIT_ALL) && $thread->join();
?>
--EXPECT--
int(1)
int(1)
int(1)
