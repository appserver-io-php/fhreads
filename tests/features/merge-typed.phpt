--TEST--
merge() respects types and readonly
--FILE--
<?php
class M {
    public function __construct(public $o) {}
    public function __serialize(): array { for ($i = 0; $i < 5000; $i++) $this->o->{"n$i"} = $i; return []; }
    public function __unserialize(array $d): void {}
}
class T extends Threaded {
    public int $x = 1;
    public string $s = 'abc';
    public readonly int $r;
    public function __construct() { $this->r = 1; }
}
function attempt($f) { try { $f(); echo "ok\n"; } catch (Error $e) { echo get_class($e), ': ', $e->getMessage(), "\n"; } }
$t = new T;
attempt(fn() => $t->merge(['x' => 'abc']));
attempt(fn() => $t->merge(['x' => '5', 's' => 12]));
var_dump($t->x, $t->s);
attempt(fn() => $t->merge(['r' => 2]));
attempt(fn() => $t->merge(['x' => 'abc', 'r' => 2, 'new' => 1], false));
attempt(fn() => $t->offsetUnset('r'));
var_dump($t->x, $t->r, $t->new);
$other = new Threaded;
$other->x = 'text';
attempt(fn() => $t->merge($other));

/* the source grows while it is read */
$o = new stdClass;
$o->first = 1;
$o->m = new M($o);
$o->last = 2;
$t = new Threaded;
$t->merge($o);
var_dump(count($t), $t->last);
?>
--EXPECT--
TypeError: Cannot assign string to property T::$x of type int
ok
int(5)
string(2) "12"
Error: Cannot modify readonly property T::$r
ok
Error: Cannot unset readonly property T::$r
int(5)
int(1)
int(1)
TypeError: Cannot assign string to property T::$x of type int
int(3)
int(2)
