--TEST--
Threaded objects inside plain objects and arrays stay shared
--FILE--
<?php
class Box {
    public $label = 'box';
    public $inner;
    public $list = [];
}

$t = new class extends Thread {
    public $box;
    public $array;

    public function run() {
        $box = $this->box;
        $box->label = 'changed in thread';
        $box->inner->n = 2;
        $box->list['x']->n = 3;
        $array = $this->array;
        $array['deep'][0]->n = 4;
        var_dump($box->inner === $box->list['same']);
    }
};

$inner = new Threaded;
$x = new Threaded;
$y = new Threaded;
$box = new Box;
$box->inner = $inner;
$box->list = ['x' => $x, 'same' => $inner];
$t->box = $box;
$t->array = ['deep' => [$y]];
$t->start();
$t->join();
var_dump($inner->n, $x->n, $y->n, $t->box->label);
var_dump($t->box->inner === $inner, $t->array['deep'][0] === $y);
?>
--EXPECT--
bool(true)
int(2)
int(3)
int(4)
string(3) "box"
bool(true)
bool(true)
