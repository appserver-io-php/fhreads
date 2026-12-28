--TEST--
Call sites that see members at changing positions, in objects of different classes and in several threads
--INI--
opcache.enable_cli=1
opcache.jit=tracing
opcache.jit_buffer_size=32M
--FILE--
<?php
/* Each object is compared with an array that gets the same modifications. Every
 * member has exactly one call site per operation, which all objects share. */
class Plain extends Threaded {}
class First extends Threaded { public $a = 1; public $b = 2; public $c = 3; public $d = 4; }
class Last extends Threaded { public $x = 0; public $d = 4; public $c = 3; public $b = 2; public $a = 1; }
class Typed extends Threaded { public string $s = 's'; public int|string|null $c = 3; public int|string|null $a = 1; }
class Child extends First { public $e = 5; public $a = 'child'; }

function get($o, $k) {
    return match ($k) { 0 => $o->a, 1 => $o->b, 2 => $o->c, 3 => $o->d };
}
function coalesce($o, $k) {
    return match ($k) { 0 => $o->a ?? 'none', 1 => $o->b ?? 'none', 2 => $o->c ?? 'none', 3 => $o->d ?? 'none' };
}
function has($o, $k) {
    return match ($k) { 0 => isset($o->a), 1 => isset($o->b), 2 => isset($o->c), 3 => isset($o->d) };
}
function set($o, $k, $v) {
    match ($k) { 0 => $o->a = $v, 1 => $o->b = $v, 2 => $o->c = $v, 3 => $o->d = $v };
}
function inc($o, $k) {
    match ($k) { 0 => $o->a++, 1 => $o->b++, 2 => $o->c++, 3 => $o->d++ };
}
function del($o, $k) {
    switch ($k) { case 0: unset($o->a); break; case 1: unset($o->b); break; case 2: unset($o->c); break; case 3: unset($o->d); }
}

function check(int $seed, int $rounds): string {
    mt_srand($seed);
    $names = ['a', 'b', 'c', 'd'];
    $objects = $models = [];
    foreach ([Plain::class, First::class, Last::class, Typed::class, Child::class, Plain::class, First::class] as $class) {
        $objects[] = $o = new $class;
        $models[] = (array) $o;
    }
    for ($i = 0; $i < $rounds; $i++) {
        /* runs on one object and changes between them */
        $n = $i % 200 < 100 ? intdiv($i, 200) % count($objects) : mt_rand(0, count($objects) - 1);
        $o = $objects[$n];
        $m = &$models[$n];
        $k = mt_rand(0, 3);
        $name = $names[$k];
        switch (mt_rand(0, 11)) {
            case 0: del($o, $k); unset($m[$name]); break;
            case 1: case 2: set($o, $k, $i); $m[$name] = $i; break;
            case 3: set($o, $k, "s$i"); $m[$name] = "s$i"; break;
            case 4: if (is_int($m[$name] ?? null)) { inc($o, $k); $m[$name]++; } break;
            /* moves the members that follow */
            case 5: $o["n$i"] = $i; $m["n$i"] = $i; break;
            case 6: if (count($m) > 30) { foreach ($m as $key => $_) if ($key[0] === 'n') { unset($o[$key], $m[$key]); } } break;
            case 7: if (coalesce($o, $k) !== ($m[$name] ?? 'none')) return "coalesce, round $i"; break;
            case 8: if (has($o, $k) !== isset($m[$name])) return "isset, round $i"; break;
            default:
                if (isset($m[$name]) && (get($o, $k) !== $m[$name] || get($o, $k) !== $m[$name])) return "read, round $i";
        }
        if ($i % 1000 === 0) {
            $copy = (array) $o; $model = $m;
            ksort($copy); ksort($model);
            if ($copy !== $model) return "contents, round $i";
        }
    }
    return 'ok';
}

class T extends Thread {
    public $result;
    public function __construct(public int $seed) {}
    public function run() { $this->result = check($this->seed, 20000); }
}
echo check(1, 60000), "\n";
$threads = [];
for ($i = 0; $i < 4; $i++) { $threads[] = $t = new T($i); $t->start(); }
echo check(5, 20000), "\n";
foreach ($threads as $t) { $t->join(); echo $t->result, "\n"; }
?>
--EXPECT--
ok
ok
ok
ok
ok
ok
