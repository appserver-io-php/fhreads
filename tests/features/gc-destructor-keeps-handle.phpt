--TEST--
A destructor run by the cycle collector picks up the object that is just released
--FILE--
<?php
class D extends Threaded {
    public $o;
    public $all;
    public function __destruct() { if ($this->all) { foreach ($this->all as $x) $GLOBALS['kept'][] = $x; } }
}
$kept = [];
$all = new Threaded;
$a = new D;
$b = new D;
$a->o = $b;
$b->o = $a;
$a->all = $all;
unset($a, $b);
for ($i = 0; $i < 10050; $i++) {
    $d = new D;
    $d->o = $all;
    $all[] = $d;
}
unset($d);
gc_collect_cycles();
/* the collector starts on its own at about 10000 candidates */
var_dump(count($kept) > 9000, end($kept)->o === $all);
?>
--EXPECT--
bool(true)
bool(true)
