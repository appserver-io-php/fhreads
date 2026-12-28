--TEST--
PTHREADS_ALLOW_HEADERS is accepted together with the other flags
--FILE--
<?php
class T extends Thread {
    public function run() {
        @header('X-Test: 1');
        echo "ok\n";
    }
}
foreach ([PTHREADS_ALLOW_HEADERS, PTHREADS_INHERIT_ALL | PTHREADS_ALLOW_HEADERS, PTHREADS_INHERIT_ALL | PTHREADS_ALLOW_HEADERS | PTHREADS_ALLOW_GLOBALS] as $options) {
    $t = new T;
    $t->start($options);
    $t->join();
}
?>
--EXPECT--
ok
ok
ok
