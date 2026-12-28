--TEST--
PTHREADS_INHERIT_INCLUDES
--FILE--
<?php
class T extends Thread {
    public function run() {
        var_dump(include_once __DIR__ . '/inherit-includes.inc');
    }
}
include_once __DIR__ . '/inherit-includes.inc';
foreach ([PTHREADS_INHERIT_INCLUDES, PTHREADS_INHERIT_ALL, PTHREADS_INHERIT_ALL & ~PTHREADS_INHERIT_INCLUDES] as $options) {
    $t = new T;
    $t->start($options);
    $t->join();
}
?>
--EXPECT--
bool(true)
bool(true)
string(14) "included again"
