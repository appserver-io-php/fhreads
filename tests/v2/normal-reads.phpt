--TEST--
Iterating a thread after it has written a member
--FILE--
<?php
class Test extends Thread {
    public function run() {
        $this->name = sprintf("%s", __CLASS__);
    }
}

$thread = new Test();
$thread->start();
$thread->join();
foreach ($thread as $key => $value) {
    var_dump($key, $value);
}
?>
--EXPECT--
string(4) "name"
string(4) "Test"
