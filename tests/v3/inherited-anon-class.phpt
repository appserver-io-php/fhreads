--TEST--
Anonymous Threaded class created in an anonymous thread (#658)
--FILE--
<?php
$task = new class extends Thread {
    public $prop;

    public function run()
    {
        $this->prop = new class extends Threaded {};
        var_dump($this->prop);
    }
};
$task->start() && $task->join();
?>
--EXPECTF--
object(Threaded@anonymous%s)#%d (0) {
}
