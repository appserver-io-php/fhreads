--TEST--
Arrays of plain data arrive complete, in order and independent of the original
--FILE--
<?php
$key = fn($i) => 'k' . $i; /* not a literal */
$holes = range(0, 20); unset($holes[3], $holes[20], $holes[0]);
$sparse = []; for ($i = 0; $i < 300; $i++) $sparse[$key($i)] = $i; for ($i = 0; $i < 297; $i++) unset($sparse[$key($i)]);
$sparseList = range(0, 300); for ($i = 0; $i < 298; $i++) unset($sparseList[$i]);
$emptied = [5 => 1]; unset($emptied[5]);
$popped = range(0, 200); array_splice($popped, 2);
$text = $key('text'); $ref = ['a' => 1, 'b' => $text]; foreach ($ref as &$r); unset($r);
$inner = [1, 2]; $refArray = [&$inner, 'x' => [$text]];
$deep = [$text]; for ($i = 0; $i < 50; $i++) $deep = [$key($i) => $deep, 'n' => $i];
/* rows with the same key strings, some with holes or in another order */
$row = []; for ($i = 0; $i < 12; $i++) $row[$key($i)] = $key($i * 7);
$table = [];
for ($i = 0; $i < 30; $i++) {
    $r = $row; $r[$key(1)] = $i;
    if ($i % 3 == 1) unset($r[$key(2)], $r[$key(11)]);
    if ($i % 5 == 1) $r = array_reverse($r);
    if ($i % 7 == 1) $r[$key("new$i")] = [$r, $r];
    if ($i % 11 == 1) $r = array_values($r);
    $table[] = $r;
    if ($i % 13 == 1) $table["k$i"] = [];
}
$cases = [
    'table' => $table,
    'list' => [1, 2.5, true, false, null, 'x', '', $text], 'one' => [1], 'holes' => $holes, 'sparse' => $sparse,
    'sparseList' => $sparseList, 'emptied' => $emptied, 'popped' => $popped, 'negative' => [-5 => 'a', 3 => 'b', 'z' => 'c'],
    'map' => [$key(1) => $text, $key(2) => [$key(3) => $text, 'lit' => []], '' => $key(4), 'q' => 7],
    'empties' => [[], [[]], [$emptied]], 'ref' => $ref, 'refArray' => $refArray, 'deep' => $deep,
    'rows' => array_map(fn($i) => ['id' => $i, $key('name') => $key($i), 'tags' => [$key($i), $i]], range(0, 40)),
    'mixed' => [new Threaded, [1, 2, $text], [[$text => $text]]],
];
class Echoer extends Thread {
    public function __construct(public $in) {}
    public function run() {
        $this->same = $this->in;
        $a = $this->in;
        /* make the tables grow and shrink */
        for ($i = 0; $i < 20; $i++) { $a[] = $i; $a["new$i"] = [$i]; }
        for ($i = 0; $i < 40; $i++) array_pop($a);
        $this->grown = $a;
    }
}
foreach ($cases as $name => $a) {
    $t = new Echoer($a);
    $t->start(); $t->join();
    $ok = $t->same == $a && array_keys($t->same) === array_keys($a) && $t->in == $a && $t->grown == $a;
    if ($name !== 'mixed') $ok = $ok && $t->same === $a && $t->in === $a;
    foreach ($a as $k => $v) if (!array_key_exists($k, $t->same) || ($name !== 'mixed' && $t->same[$k] !== $v)) $ok = false;
    /* the next free key survives, too */
    $x = $a; $y = $t->same; $x[] = 1; $y[] = 1;
    if (array_key_last($x) !== array_key_last($y)) $ok = false;
    if (!$ok) { echo "$name differs\n"; var_dump($a, $t->same); }
}

/* The original changes later, also behind a reference. */
$o = new Threaded;
$v = 1; $a = [&$v, $key(1) => $text];
$o->a = $a; $o->b = $a; $o->c = $a; $v = 2; $o->d = $a;
echo $o->a[0], $o->b[0], $o->c[0], $o->d[0], "\n";

/* An error handler sees the array in the middle of a sort. */
$words = ['b' => [1], 'c' => 'x', 'a' => [2], $key('d') => 'y', 'e' => [3]];
set_error_handler(function () use ($o) { global $words; $o->during = $words; return true; });
sort_it($words);
function sort_it(&$w) { asort($w, SORT_STRING); }
restore_error_handler();
$d = $o->during;
var_dump(count($d) === 5);
foreach ($d as $k => $v) if (!isset($d[$k]) || $d[$k] !== $v) echo "$k cannot be found\n";
echo "done\n";
?>
--EXPECT--
1112
bool(true)
done
