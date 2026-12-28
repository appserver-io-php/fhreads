--TEST--
Only the creator may start and join a thread
--FILE--
<?php
class Child extends Thread {
    public $n = 0;
    public function run() { $this->n = 1; }
}
class T extends Thread {
    public $child;
    public $what;

    public function __construct($child, $what) {
        $this->child = $child;
        $this->what = $what;
    }
    public function run() {
        try {
            $this->child->{$this->what}();
        } catch (RuntimeException $e) {
            echo $this->what, ' ', get_class($e), "\n";
        }
    }
}
$child = new Child;
foreach (['start', 'join'] as $what) {
    $t = new T($child, $what);
    $t->start();
    $t->join();
    if ($what === 'start') {
        var_dump($child->isStarted(), $child->start());
    }
}
var_dump($child->isJoined(), $child->join(), $child->isJoined(), $child->n);
?>
--EXPECT--
start RuntimeException
bool(false)
bool(true)
join RuntimeException
bool(false)
bool(true)
bool(true)
int(1)
