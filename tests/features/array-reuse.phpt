--TEST--
Copies of larger arrays are reused as long as the shared array is the same one
--FILE--
<?php
$t = new Threaded;
$t->list = range(1, 100);
$t->map = array_combine(array_map(fn($i) => "key$i", range(1, 50)), array_fill(0, 50, [str_repeat('x', 3)]));
$bad = 0;
for ($i = 0; $i < 200; $i++) {
    $t->other = $i; /* the object has changed */
    $a = $t->list;
    if ($a !== range(1, 100)) $bad++;
    $a[] = $i; /* must not be visible to the next reader */
    $a[0] = 'changed';
    $m = $t->map;
    if (count($m) !== 50 || $m['key7'] !== ['xxx']) $bad++;
    $m['key7'][] = 'more';
    if ($i % 10 == 9) {
        /* new arrays, probably at the address of an old one */
        $t->list = range(2, 101);
        if ($t->list[0] !== 2 || $t->list[99] !== 101) $bad++;
        $t->list = range(1, 100);
    }
}
var_dump($bad);

/* arrays with objects are not kept: the destructor runs right away */
class D extends Threaded { public function __destruct() { echo "destruct\n"; } }
$t->objects = [new D] + range(0, 30);
for ($i = 0; $i < 3; $i++) { $t->other = $i; $o = $t->objects; }
unset($o, $t->objects);
echo "end\n";
?>
--EXPECT--
int(0)
destruct
end
