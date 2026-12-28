--TEST--
Threads starting threads, results passed upwards
--FILE--
<?php
class Tree extends Thread {
    public $depth;
    public $sum = 0;

    public function __construct($depth) { $this->depth = $depth; }
    public function run() {
        $sum = 1;
        if ($this->depth > 0) {
            $children = [];
            for ($i = 0; $i < 3; $i++) {
                $children[$i] = new Tree($this->depth - 1);
                $children[$i]->start();
            }
            foreach ($children as $child) {
                $child->join();
                $sum += $child->sum;
            }
        }
        $this->sum = $sum;
    }
}
$t = new Tree(3);
$t->start();
$t->join();
var_dump($t->sum);
?>
--EXPECT--
int(40)
