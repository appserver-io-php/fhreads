--TEST--
A thread that dies inside synchronized() releases the monitor
--FILE--
<?php
class T extends Thread {
    public $shared;
    public $how;

    public function __construct($shared, $how) {
        $this->shared = $shared;
        $this->how = $how;
    }

    public function run() {
        $this->shared->synchronized(function () {
            $this->shared->synchronized(function () {
                match ($this->how) {
                    'exit' => exit(),
                    'exception' => throw new Exception('uncaught'),
                    'fatal' => eval('interface I { function a(); } class C implements I {}'),
                };
            });
        });
    }
}
$shared = new Threaded;
foreach (['exit', 'exception', 'fatal'] as $how) {
    $t = new T($shared, $how);
    $t->start();
    $t->join();
    $shared->synchronized(function () use ($how) {
        echo "\nfree after $how\n";
    });
}
?>
--EXPECTF--
free after exit

Fatal error: Uncaught Exception: uncaught in %s:%d
%A
free after exception

Fatal error: Class C contains 1 abstract method %A
free after fatal
