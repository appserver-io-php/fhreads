--TEST--
Output buffers belong to one thread
--FILE--
<?php
class T extends Thread {
    public $captured;
    public function run() {
        ob_start();
        echo 'inside thread';
        $this->captured = ob_get_clean();
    }
}
ob_start();
$t = new T;
$t->start();
$t->join();
$main = ob_get_clean();
var_dump($main, $t->captured);
?>
--EXPECT--
string(0) ""
string(13) "inside thread"
