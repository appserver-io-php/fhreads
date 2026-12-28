--TEST--
Anonymous task class declared after the worker was started
--FILE--
<?php
$worker = new Worker();
$worker->start();

$task = new class extends Threaded {
    /** z */
    const Z = 1;
    /** a */
    static $a = 2;
    /** c */
    public $c = false;

    public function run() {
        var_dump($this instanceof Threaded, self::Z, self::$a, $this->c);
    }
};

$worker->stack($task);
$worker->shutdown();
?>
--EXPECT--
bool(true)
int(1)
int(2)
bool(false)
