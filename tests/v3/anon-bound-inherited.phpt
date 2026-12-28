--TEST--
Anonymous task class known before the worker starts
--FILE--
<?php
$worker = new Worker();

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

$worker->start();
$worker->stack($task);
$worker->shutdown();
?>
--EXPECT--
bool(true)
int(1)
int(2)
bool(false)
