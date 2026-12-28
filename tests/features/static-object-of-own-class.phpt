--TEST--
A static member that holds an object of its own class arrives as that object
--FILE--
<?php
$w = new Worker;
$w->start();
if (true) {
    class Registry extends Threaded {
        public static $instance;
        public $n = 0;
        public $same;
        public function run() {
            self::$instance->n++;
            $this->same = self::$instance === $this;
        }
    }
}
Registry::$instance = $r = new Registry;
$w->stack($r);
$w->shutdown();
var_dump($r->n, $r->same, count($r) >= 2);
?>
--EXPECT--
int(1)
bool(true)
bool(true)
