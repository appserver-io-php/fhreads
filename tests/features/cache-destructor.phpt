--TEST--
A destructor uses an object whose outdated local values are just being released
--FILE--
<?php
class Child extends Threaded {
    public $name;
    public function __construct($name) { $this->name = $name; }
    public function __destruct() {
        global $o;
        /* fills the local values again and makes them outdated once more */
        echo $this->name, ': ', $o->a, $o->a, ' ', $o->b, $o->b, "\n";
        $o->merge(['b' => $o->b + 1]);
        echo $this->name, ': ', $o->a, $o->a, ' ', $o->b, $o->b, "\n";
    }
}
class O extends Threaded { public $child; public $a = 1; public $b = 1; }

$o = new O;
for ($i = 0; $i < 3; $i++) {
    $o->child = new Child("child $i");
    /* now only the local values of $o keep the child alive after merge() */
    $o->child; $o->child; $o->a; $o->a;
    $o->merge(['child' => null, 'a' => $i + 2]);
    var_dump($o->a, $o->a, $o->b, $o->b, $o->child);
}
var_dump((array) $o);
?>
--EXPECT--
child 0: 22 11
child 0: 22 22
int(2)
int(2)
int(2)
int(2)
NULL
child 1: 33 22
child 1: 33 33
int(3)
int(3)
int(3)
int(3)
NULL
child 2: 44 33
child 2: 44 44
int(4)
int(4)
int(4)
int(4)
NULL
array(3) {
  ["child"]=>
  NULL
  ["a"]=>
  int(4)
  ["b"]=>
  int(4)
}
