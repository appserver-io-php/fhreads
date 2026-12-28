--TEST--
array_walk(), hooks next to __set(), null as a referenced offset, isGarbage()
--FILE--
<?php
$t = new Threaded;
$t[] = 1;
$t[] = 2;
$n = 0;
@array_walk($t, function ($v, $k) use (&$n) { if (++$n > 10) die("endless\n"); echo "$k=>$v\n"; });

class H extends Threaded {
    public $v { get => 42; set { echo "set hook\n"; } }
    public function __set($n, $v) { echo "__set $n\n"; }
}
$h = new H;
$h->v = 1;
$h->other = 1;

$k = null;
$r = &$k;
$t = new Threaded;
$t[$k] = 1;
var_dump(isset($t[0]));

class C extends Collectable { public function mark() { $this->garbage = str_repeat('abc', 100); } }
$c = new C;
$c->mark();
var_dump($c->isGarbage());
?>
--EXPECT--
0=>1
1=>2
set hook
__set other
bool(true)
bool(true)
