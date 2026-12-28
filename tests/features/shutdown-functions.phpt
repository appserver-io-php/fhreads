--TEST--
Shutdown functions and destructors at the end of a thread
--FILE--
<?php
class Plain {
    public function __destruct() { echo "plain destructor\n"; }
}
class T extends Thread {
    public $n = 1;

    public function run() {
        static $keep;
        $keep = new Plain;
        register_shutdown_function([$this, 'atEnd'], 'a');
        register_shutdown_function(function ($x) {
            echo "closure $x ", $this->n, "\n";
            register_shutdown_function(fn() => print("nested\n"));
        }, 'b');
        echo "run\n";
    }
    public function atEnd($x) {
        echo "method $x\n";
        $this->n = 2;
    }
}
$t = new T;
$t->start();
$t->join();
var_dump($t->n);
register_shutdown_function(function () { echo "main\n"; });
?>
--EXPECT--
run
method a
closure b 2
nested
plain destructor
int(2)
main
