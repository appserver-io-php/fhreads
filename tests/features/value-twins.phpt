--TEST--
A value that is stored again without a copy is never one that has changed meanwhile
--FILE--
<?php
error_reporting(E_ALL);
$o = new Threaded; $p = new Threaded; $bad = 0;
function check($what, $got, $expected) { if ($got !== $expected) { echo "$what is wrong\n"; } }
/* What is really stored: in this thread a wrong copy might go unnoticed. */
class Reader extends Thread {
    public function __construct(public $from) {}
    public function run() { $v = $this->from->after; $this->seen = is_array($v) ? json_encode($v) : $v; }
}
function stored($o) { $t = new Reader($o); $t->start(); $t->join(); return $t->seen; }
$long = str_repeat('a', 5000);
$list = range(1, 100);

/* loaded several times, changed, stored */
$o->s = $long; $o->l = $list; $o->m = ['x' => $list, 'y' => $long];
for ($i = 0; $i < 50; $i++) {
    $o->other = $i;
    $s = $o->s; $l = $o->l; $m = $o->m;
    $p->s = $s; $p->l = $l; $p->m = $m;
    check('string', $p->s, $long); check('list', $p->l, $list); check('map', $p->m, ['x' => $list, 'y' => $long]);
    $s[7] = 'b'; $l[7] = 'b'; $m['x'][7] = 'b'; $ref = &$m['y']; $ref .= 'b'; unset($ref);
    $p->s = $s; $p->l = $l; $p->m = $m;
    check('changed string', $p->s, 'aaaaaaab' . str_repeat('a', 4992));
    check('changed list', $p->l[7], 'b'); check('changed map', $p->m['x'][7], 'b'); check('changed map', $p->m['y'], $long . 'b');
    $s .= 'c'; $p->s = $s;
    check('longer string', strlen($p->s), 5001);
    /* sorting works in place */
    rsort($l); $p->l = $l; $p->l = $l; sort($l); $p->l = $l;
    check('sorted list', $p->l, $l);
    check('string again', $o->s, $long); check('list again', $o->l, $list);
}

/* literals */
for ($i = 0; $i < 5; $i++) {
    $a = ['name' => 'literal', 'list' => [1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 'more' => ['a' => 1, 'b' => 2, 'c' => 3]];
    $o->a = $a; $p->a = $a;
    if ($i % 2) { $a['more']['a'] = $i; $o->a = $a; }
    check('literal', $o->a['more']['a'], $i % 2 ? $i : 1); check('literal', $p->a['more']['a'], 1);
}

/* values change while an error handler stores them */
/* ($GLOBALS, because "global" makes a reference here, which crashes PHP 8.6.1) */
set_error_handler(function () use ($o, $p) { $str = $GLOBALS['str']; for ($i = 0; $i < 4; $i++) { $o->other = $i; $p->other = $i; $o->s1 = $str; $p->s1 = $str; $x = $o->s1; } unset($str); return true; });
$str = str_repeat('a', 5000) . getmypid();
$str[0] = 'xy';
$o->after = $str;
restore_error_handler();
check('string offset', stored($o), 'x' . str_repeat('a', 4999) . getmypid());
$big = []; for ($i = 0; $i < 60; $i++) $big["k$i"] = [60 - $i];
set_error_handler(function () use ($o) { global $big; for ($i = 0; $i < 4; $i++) $o->during = $big; return true; });
$big += array_flip(range(100, 160)); /* sorted into another order */
asort($big, SORT_STRING);
restore_error_handler();
$o->after = $big;
check('sorted map', stored($o), json_encode($big));

/* what lies at the address of a value that is gone is another value */
for ($i = 0; $i < 300; $i++) {
    $o->s = str_repeat(chr(97 + $i % 26), 1000); $o->other = $i;
    $x = $o->s; $o->other = 0; $x = $o->s; $p->s = $x;
    if ($p->s !== str_repeat(chr(97 + $i % 26), 1000)) $bad++;
    unset($x);
    $y = str_repeat(chr(65 + $i % 26), 1000); $p->s = $y; $p->s = $y;
    if ($p->s !== $y) $bad++;
    unset($y);
}
var_dump($bad);
?>
--EXPECT--
int(0)
