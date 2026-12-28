--TEST--
The destructor runs once, when the last reference in the process is gone
--FILE--
<?php
class D extends Threaded {
    public $log;
    public $name;

    public function __construct($name, $log) {
        $this->name = $name;
        $this->log = $log;
    }
    public function __destruct() {
        $this->log[] = $this->name;
    }
}
class T extends Thread {
    public $given;
    public $created;
    public $log;

    public function run() {
        $given = $this->given;
        $this->created = new D('created', $this->log);
        $temporary = new D('temporary', $this->log);
        unset($temporary);
        var_dump(count($this->log));
    }
}
$log = new Threaded;
$t = new T;
$t->log = $log;
$t->given = new D('given', $log);
$t->start();
$t->join();
var_dump(count($log));

$created = $t->created;
$t->created = null;
var_dump(count($log));
unset($created);
var_dump(count($log));

unset($t);
var_dump(count($log));
echo implode(' ', iterator_to_array($log)), "\n";
?>
--EXPECT--
int(1)
int(1)
int(1)
int(2)
int(3)
temporary created given
