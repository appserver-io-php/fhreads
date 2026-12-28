--TEST--
A Threaded object has one handle per thread
--FILE--
<?php
class T extends Thread {
    public $a;
    public $b;
    public $list;

    public function run() {
        $a = $this->a;
        var_dump($a === $this->a, $this['a'] === $a, $a === $this->b, $this->list[0] === $a);
        var_dump($this === Thread::getCurrentThread());
        $this->a->owner = $this;
        var_dump($this->a->owner === $this);
        var_dump(spl_object_id($this->a) === spl_object_id($this->b));
    }
}
$o = new Threaded;
$t = new T;
$t->a = $o;
$t->b = $o;
$t->list = [$o];
var_dump($t->a === $o, $t->a === $t->a, $t->a === $t->b);
$t->start();
$t->join();
var_dump($o->owner === $t);
unset($o->owner);

$map = new WeakMap;
$map[$o] = 'known';
var_dump($map[$t->a]);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
string(5) "known"
