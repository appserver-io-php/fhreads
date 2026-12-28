--TEST--
Threads use many parts of the engine
--EXTENSIONS--
tsprobe
--FILE--
<?php
$code = <<<'PHP'
namespace App;
interface Named { const X = 1; function name(): string; }
enum Suit: string { case A = 'a'; case B = 'b'; }
abstract class Base implements Named { static $n = 0; public ?\Closure $c = null; function __get($k) { return $k; } }
final class Child extends Base { function name(): string { static $calls = 0; return static::class . ++$calls . $this->nope; } }
function gen($n) { for ($i = 0; $i < $n; $i++) yield $i => str_repeat('x', $i); }
$o = new Child; $o->c = function () use ($o) { return $o->name(); };
for ($i = 0; $i < 50; $i++) { ($o->c)(); Child::$n++; Suit::from('a')->name; }
foreach (gen(20) as $k => $v) { preg_match('/x+/', $v); strtoupper($v); sprintf('%05.2f %s', $k, $v); }
try { throw new \LogicException('x'); } catch (\Exception $e) { $e->getTraceAsString(); }
$x = unserialize(serialize([1, 'a' => new \ArrayObject([1, 2]), 2.5])); json_encode([1.5, 'ä']);
date_default_timezone_set('Europe/Berlin'); date('c'); new \DateTimeImmutable('tomorrow'); setlocale(LC_ALL, 0);
$r = new \ReflectionClass(\ArrayObject::class); $r->getMethods(); (string) $r;
ini_set('precision', '10'); ini_get_all(); get_defined_constants(); random_int(1, 5); mt_rand();
$l = [3, 1, 2]; usort($l, fn($a, $b) => $a <=> $b); spl_object_id($o); getenv('PATH'); ob_start(); echo 'x'; ob_end_clean();
$f = tempnam(sys_get_temp_dir(), 'p'); file_put_contents($f, '<?php return static fn() => 42;'); (include $f)(); unlink($f);
$fiber = new \Fiber(function () { \Fiber::suspend(1); }); $fiber->start(); $fiber->resume();
gc_collect_cycles();
PHP;
var_dump(tsprobe_run($code, 8, 5));
?>
--EXPECT--
int(8)
