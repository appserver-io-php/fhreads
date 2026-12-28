--TEST--
Fatal error: output, state and termination info
--FILE--
<?php
class T extends Thread {
    public function run() {
        register_shutdown_function(function () {
            var_dump(str_contains(error_get_last()['message'], 'abstract method'));
        });
        eval('interface I { function a(); } class C implements I {}');
        echo "must not be printed\n";
    }
}
$t = new T;
$t->start();
$t->join();
var_dump($t->isTerminated());
$info = $t->getTerminationInfo();
var_dump(is_string($info['file']), is_int($info['line']), str_contains($info['message'], 'abstract method'));

/* the next thread is fine */
$t = new class extends Thread {
    public function run() { echo "next thread\n"; }
};
$t->start();
$t->join();
var_dump($t->isTerminated());
?>
--EXPECTF--
Fatal error: Class C contains 1 abstract method %A
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
next thread
bool(false)
