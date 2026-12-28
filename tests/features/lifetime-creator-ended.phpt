--TEST--
Objects created in a finished thread stay fully usable
--FILE--
<?php
class Item extends Threaded {
    public $n;
    public $children;

    public function __construct($n) {
        $this->n = $n;
        $this->children = new Threaded;
    }
    public function add(Item $child) {
        $this->children[] = $child;
        return $this;
    }
    public function sum() {
        $sum = $this->n;
        foreach ($this->children as $child) {
            $sum += $child->sum();
        }
        return $sum;
    }
}
class Producer extends Thread {
    public $store;
    public $closure;

    public function __construct($store) {
        $this->store = $store;
    }
    public function run() {
        $this->store['tree'] = (new Item(1))->add((new Item(2))->add(new Item(3)))->add(new Item(4));
        $this->store['array'] = [new Item(5), 'x' => 'y'];
        $this->store['closure'] = function (Item $item) { return $item->sum() * 2; };
    }
}
class Consumer extends Thread {
    public $store;

    public function __construct($store) {
        $this->store = $store;
    }
    public function run() {
        $this->store['tree']->add(new Item(10));
        $this->store['result'] = ($this->store['closure'])($this->store['tree']);
    }
}

$store = new Threaded;
$producer = new Producer($store);
$producer->start();
$producer->join();
unset($producer);

$consumer = new Consumer($store);
$consumer->start();
$consumer->join();
unset($consumer);

var_dump($store['tree']->sum(), $store['result'], $store['array'][0]->sum());
$tree = $store['tree'];
unset($store);
$tree->synchronized(function () use ($tree) {
    var_dump($tree->wait(1000));
});
var_dump($tree->add(new Item(100))->sum());
?>
--EXPECT--
int(20)
int(40)
int(5)
bool(false)
int(120)
