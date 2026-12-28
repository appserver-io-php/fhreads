--TEST--
clone copies the store, not the members
--FILE--
<?php
class C extends Threaded {
    public $n = 1;
    public $child;
    protected $list = [1, 2];

    public function __clone() {
        echo "__clone\n";
        $this->list = [3];
    }
    public function list() { return $this->list; }
}
$a = new C;
$a->child = new Threaded;
$a['dynamic'] = 'd';
$b = clone $a;
$b->n = 2;
$b['dynamic'] .= '!';
$b->child->x = 'shared';
var_dump($a === $b, get_class($b), $a->n, $b->n, $a['dynamic'], $b['dynamic']);
var_dump($a->list(), $b->list());
var_dump($a->child === $b->child, $a->child->x, count($a), count($b));
?>
--EXPECT--
__clone
bool(false)
string(1) "C"
int(1)
int(2)
string(1) "d"
string(2) "d!"
array(2) {
  [0]=>
  int(1)
  [1]=>
  int(2)
}
array(1) {
  [0]=>
  int(3)
}
bool(true)
string(6) "shared"
int(4)
int(4)
