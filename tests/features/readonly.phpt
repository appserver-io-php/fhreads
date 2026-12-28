--TEST--
Readonly members can be written once, in no thread twice
--FILE--
<?php
class T extends Thread {
    public readonly int $id;
    public readonly array $list;

    public function __construct(int $id, public readonly Threaded $shared) {
        $this->id = $id;
    }

    public function check() {
        foreach ([
            fn() => $this->id = 5,
            fn() => $this->id++,
            function () { unset($this->id); },
            fn() => $this->shared = new Threaded,
        ] as $f) {
            try {
                $f();
                echo "accepted\n";
            } catch (Error $e) {
                echo get_class($e), ': ', $e->getMessage(), "\n";
            }
        }
    }

    public function run() {
        $this->check();
        $this->list = [1];
        $this->shared->n = 1;
        var_dump($this->id);
    }
}

$t = new T(3, new Threaded);
$t->check();
echo "--\n";
$t->start();
$t->join();
var_dump($t->id, $t->list, $t->shared->n);
?>
--EXPECT--
Error: Cannot modify readonly property T::$id
Error: Cannot modify readonly property T::$id
Error: Cannot unset readonly property T::$id
Error: Cannot modify readonly property T::$shared
--
Error: Cannot modify readonly property T::$id
Error: Cannot modify readonly property T::$id
Error: Cannot unset readonly property T::$id
Error: Cannot modify readonly property T::$shared
int(3)
int(3)
array(1) {
  [0]=>
  int(1)
}
int(1)
