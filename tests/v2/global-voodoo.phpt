--TEST--
Thread::globally()
--FILE--
<?php
class Test extends Thread {
    public function run() {
        global $var;

        Thread::globally(function () {
            global $var;
            $var = new stdClass;
        });

        Thread::globally(Closure::bind(function () {
            global $var;
            var_dump($this === Thread::getCurrentThread());
            var_dump($var);
        }, $this));

        var_dump($var);
        var_dump(Thread::globally(function ($a, $b) { return $a + $b; }, 1, 2));
    }
}

$test = new Test();
$test->start();
$test->join();
?>
--EXPECTF--
bool(true)
object(stdClass)#%d (0) {
}
object(stdClass)#%d (0) {
}
int(3)
