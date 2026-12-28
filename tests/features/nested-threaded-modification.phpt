--TEST--
Threaded members can be modified in place at any depth
--FILE--
<?php
class T extends Thread {
    public $store;

    public function __construct() {
        $this->store = new Threaded;
        $this->store['list'] = new Volatile;
        $this->store->object = new Stackable;
    }

    public function run() {
        $this->store[] = 1;
        $this->store['list'][] = 'a';
        $this->store['list'][] = 'b';
        $this->store->object->deep = new Threaded;
        $this->store->object->deep['x'] = 'y';
        unset($this->store['list'][0]);
        $this->store->object->n = 1;
        $this->store->object->n += 4;
    }
}
$t = new T;
$t->start();
$t->join();
var_dump($t->store[0], count($t->store['list']), $t->store['list'][1]);
var_dump($t->store->object->deep->x, $t->store->object->n, isset($t->store->object->deep['z']));
?>
--EXPECT--
int(1)
int(1)
string(1) "b"
string(1) "y"
int(5)
bool(false)
