--TEST--
Object of an anonymous class that is not Threaded (#659)
--FILE--
<?php
$task = new class extends Thread {
    public $prop;

    public function run()
    {
        $this->prop = new class { public $a = 1; };
        var_dump($this->prop);
    }
};
$task->start() && $task->join();
?>
--EXPECTF--
object(class@anonymous%s)#%d (1) {
  ["a"]=>
  int(1)
}
