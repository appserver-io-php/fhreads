--TEST--
Stress: nested Threaded objects created, moved and dropped by many threads
--FILE--
<?php
class Node extends Threaded {
    public $n;
    public $left;
    public $right;
    public function __construct($n, $depth) {
        $this->n = $n;
        if ($depth > 0) {
            $this->left = new Node($n, $depth - 1);
            $this->right = new Node($n, $depth - 1);
        }
    }
    public function check($n) {
        return $this->n === $n && (!$this->left || $this->left->check($n) && $this->right->check($n));
    }
}
class T extends Thread {
    public $slots;
    public $bad;
    public $seed;
    public function __construct($slots, $seed) {
        $this->slots = $slots;
        $this->seed = $seed;
    }
    public function run() {
        $slots = $this->slots;
        $random = new Random\Randomizer(new Random\Engine\Mt19937($this->seed));
        $bad = 0;
        for ($i = 0; $i < 1000; $i++) {
            $slot = $random->getInt(0, 19);
            switch ($random->getInt(0, 3)) {
                case 0:
                    $slots[$slot] = new Node($i, 3);
                    break;
                case 1:
                    unset($slots[$slot]);
                    break;
                case 2:
                    $slots[$random->getInt(0, 19)] = $slots[$slot] ?? null;
                    break;
                case 3:
                    $node = $slots[$slot] ?? null;
                    if ($node && !$node->check($node->n)) $bad++;
                    break;
            }
        }
        $this->bad = $bad;
    }
}
$slots = new Threaded;
$threads = [];
for ($i = 0; $i < 16; $i++) {
    $threads[$i] = new T($slots, $i);
    $threads[$i]->start();
}
$bad = 0;
foreach ($threads as $thread) {
    $thread->join();
    $bad += $thread->bad;
}
foreach ($slots as $node) {
    if ($node && !$node->check($node->n)) $bad++;
}
var_dump($bad);
?>
--EXPECT--
int(0)
